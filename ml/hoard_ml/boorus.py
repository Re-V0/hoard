# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""Candidates for the feed: posts the user does not have, from the sites
they chose (sources.py), found by the tags most typical of what they keep.

Polite on purpose: one API request per second and a few pictures per second
for each site, an honest User-Agent, and only a small picture of each post -
never the file itself, unless the user saves or copies it.
"""

import io
import json
import math
import re
import time
import urllib.parse
import urllib.request
from collections import Counter
from pathlib import Path

from PIL import Image

from . import db as pindb
from . import paths
from . import sources as sites

SITE = "Danbooru"
BASE = "https://danbooru.donmai.us"
USER_AGENT = "hoard/0.5 (personal prototype)"
SKIPPED_EXTENSIONS = {"mp4", "webm", "zip", "swf", "mkv", "mov"}
PREVIEW_SIZE = 360
# How deep one search goes when the first pages hold nothing new.
MAX_PAGES = 4

# Tags on a large share of all posts describe nothing in particular.
TOO_COMMON = 1_500_000
_UNSAFE = re.compile(r'[\\/:*?"<>|\s]')


class Polite:
    """Waits so that calls are at least `interval` seconds apart."""

    def __init__(self, interval: float):
        self.interval = interval
        self.last = 0.0

    def wait(self):
        delay = self.last + self.interval - time.monotonic()
        if delay > 0:
            time.sleep(delay)
        self.last = time.monotonic()


API = Polite(1.0)
IMAGES = Polite(0.25)
_per_host: dict[tuple[str, str], Polite] = {}


def limiter_for(url: str, kind: str) -> Polite:
    """One API limiter and one picture limiter per host."""
    key = (urllib.parse.urlparse(url).hostname or "", kind)
    if key not in _per_host:
        _per_host[key] = Polite(1.0 if kind == "api" else 0.25)
    return _per_host[key]


def get(url: str, limiter: Polite, headers: dict | None = None) -> bytes:
    limiter.wait()
    request = urllib.request.Request(url, headers={"User-Agent": USER_AGENT, **(headers or {})})
    with urllib.request.urlopen(request, timeout=30) as response:
        return response.read()


def tag_counts(names: list[str]) -> dict[str, int]:
    """How many posts on Danbooru carry each tag. Danbooru stands in for
    every site: tag names are mostly shared, and it is the largest."""
    counts = {}
    for start in range(0, len(names), 100):
        chunk = names[start:start + 100]
        query = urllib.parse.urlencode({"search[name_comma]": ",".join(chunk), "limit": 1000,
                                        "only": "name,post_count"})
        for tag in json.loads(get(f"{BASE}/tags.json?{query}", API)):
            counts[tag["name"]] = tag["post_count"]
    return counts


def distinctive_tags(kept_tags: list[list[str]], site_counts: dict[str, int], blacklist: set[str],
                     limit: int, minimum: int = 2) -> list[str]:
    """Tags that are frequent in what the user keeps and rare on the site:
    count_kept * log(posts_on_site_total / posts_with_tag). A tag the site
    does not know, or one on most of its posts, says nothing. Without any
    counts (the site could not be asked) the most frequent tags are taken."""
    kept = Counter(t for tags in kept_tags for t in set(tags))
    if not site_counts:
        common = [t for t, c in kept.most_common() if c >= minimum and t.lower() not in blacklist]
        return common[:limit]
    total = max(site_counts.values(), default=1) * 10
    scored = []
    for tag, count in kept.items():
        on_site = site_counts.get(tag, 0)
        if count < minimum or on_site <= 0 or on_site > TOO_COMMON or tag.lower() in blacklist:
            continue
        scored.append((count * math.log(total / on_site), tag))
    scored.sort(reverse=True)
    return [tag for _, tag in scored[:limit]]


def acceptable(post: sites.Post, ratings: set[str], blacklist: set[str]) -> bool:
    """A picture (not a video), not deleted, of an allowed rating - a site
    that does not say a rating passes - and with no blacklisted tag."""
    if not post.id or not post.preview_url or post.extra.get("deleted"):
        return False
    if post.ext in SKIPPED_EXTENSIONS:
        return False
    if post.rating and post.rating not in ratings:
        return False
    return not ({t.lower() for t in post.tags} & blacklist)


def file_stem(source: str, post_id: str) -> str:
    return f"{_UNSAFE.sub('_', source)}_{_UNSAFE.sub('_', post_id)}"


def save_preview(url: str, source: str, post_id: str, headers: dict | None = None) -> tuple[Path, int, int]:
    """The picture shown on the board: whatever small picture the site has,
    scaled to fit 360 x 360 and kept as a JPEG. Returns it and its size."""
    target_dir = paths.thumb_dir()
    target_dir.mkdir(parents=True, exist_ok=True)
    target = target_dir / f"{file_stem(source, post_id).lower()}.jpg"
    if not target.exists():
        data = get(url, limiter_for(url, "images"), headers)
        with Image.open(io.BytesIO(data)) as image:
            image.seek(0)
            picture = image.convert("RGB")
        picture.thumbnail((PREVIEW_SIZE, PREVIEW_SIZE), Image.Resampling.LANCZOS)
        partial = target.with_suffix(".part")
        picture.save(partial, "JPEG", quality=85)
        partial.rename(target)
    with Image.open(target) as image:
        return target, image.width, image.height


def fetch_candidates(db, queries: int, per_query: int, ratings: set[str], blacklist_for,
                     chosen: list[sites.Source] | None = None, log=print, counts=None,
                     searches: list[list[str]] | None = None, discover: float = 1 / 3) -> int:
    """Searches the chosen sites for the user's most typical tags and stores
    the posts found, with their pictures. blacklist_for(name) gives a site's
    blacklist. Returns how many were added."""
    chosen = chosen if chosen is not None else [sites.find(SITE)]
    if searches is not None:
        return _fetch(db, searches, per_query, ratings, blacklist_for, chosen, log)
    kept = db.execute(
        "SELECT CASE WHEN tags != '' THEN tags ELSE guessed_tags END FROM images"
        " WHERE (kind = 'library' OR id IN (SELECT image_id FROM feedback WHERE verdict = 1))"
        " AND id NOT IN (SELECT image_id FROM feedback WHERE verdict = -1)"
    ).fetchall()
    kept_tags = [row[0].split() for row in kept if row[0]]
    names = sorted({t for tags in kept_tags for t in tags})
    if not names:
        log("nothing kept has tags yet; import the library first")
        return 0
    if counts is None:
        log(f"looking up {len(names)} tags on {SITE}")
        try:
            counts = tag_counts(names)
        except OSError as error:
            log(f"  {SITE} could not be asked ({error}); taking the most frequent tags")
            counts = {}

    # Part of the searches go to tags close to the user's taste in the tag
    # network that HOARD has not searched yet: the rest would keep asking
    # for the same few tags.
    from . import tagnet
    discoveries = []
    net = tagnet.load(db)
    wanted = int(round(queries * discover)) if net is not None else 0
    if wanted:
        global_blacklist = blacklist_for("")
        seeds = distinctive_tags(kept_tags, counts, global_blacklist, 15)
        options = tagnet.discovery_tags(net, seeds, kept_tags, wanted * 5, tagnet.searched(db), global_blacklist)
        if counts:
            try:
                counts = {**counts, **tag_counts(options)}
            except OSError:
                pass
            discoveries = tagnet.discovery_tags(net, seeds, kept_tags, wanted, tagnet.searched(db), global_blacklist,
                                                counts)
        else:
            discoveries = options[:wanted]
        if discoveries:
            log("discovering: " + ", ".join(discoveries))

    def plan(blacklist):
        usual = distinctive_tags(kept_tags, counts, blacklist, queries - len(discoveries))
        return [[t] for t in usual] + [[t] for t in discoveries if t.lower() not in blacklist]

    return _fetch(db, None, per_query, ratings, blacklist_for, chosen, log, plan)


def _fetch(db, searches, per_query, ratings, blacklist_for, chosen, log, searches_for_blacklist=None) -> int:
    """Asks each chosen site each search (a list of tags) and stores what
    is new; searches_for_blacklist(blacklist) works them out per site."""
    added = 0
    for source in chosen:
        if not source.supported:
            log(f"{source.name}: HOARD cannot search {source.flavor} sites; skipped")
            continue
        blacklist = blacklist_for(source.name)
        site_searches = searches if searches is not None else searches_for_blacklist(blacklist)
        site_searches = [s for s in site_searches if not ({t.lower() for t in s} & blacklist)]
        log(f"{source.name}: searching for " + ", ".join(" ".join(s) for s in site_searches))
        from . import tagnet
        tagnet.mark_searched(db, {t for s in site_searches for t in s})
        known = {row[0] for row in db.execute("SELECT post_id FROM images WHERE source = ?", (source.name,))}
        headers = source.headers(USER_AGENT)

        def fetch(url, extra_headers, source=source, headers=headers):
            return get(url, limiter_for(url, "api"), {**headers, **extra_headers})

        for search in site_searches:
            tag = " ".join(search)
            # Further pages while the first ones hold only what is known:
            # "Find new" again finds new pictures, not the same ones.
            new = found = 0
            for page in range(1, MAX_PAGES + 1):
                try:
                    posts = sites.search(source, search, page, per_query, fetch)
                except (OSError, ValueError, sites.SourceError) as error:
                    log(f"  {tag}: {error}")
                    break
                found += len(posts)
                for post in posts:
                    if post.id in known or not acceptable(post, ratings, blacklist):
                        continue
                    try:
                        thumb, width, height = save_preview(post.preview_url, source.name, post.id, headers)
                    except (OSError, ValueError, Image.DecompressionBombError) as error:
                        log(f"  picture of {post.id} failed: {error}")
                        continue
                    if pindb.add_image(db, kind="candidate", source=source.name, post_id=post.id,
                                       thumb_path=str(thumb), post_url=post.post_url, width=width, height=height,
                                       tags=" ".join(post.tags), rating=post.rating, file_url=post.file_url,
                                       meta=post.meta()):
                        added += 1
                        new += 1
                        known.add(post.id)
                    # At once: no write lock is held while the next picture downloads.
                    db.commit()
                if new >= per_query // 2 or len(posts) < per_query:
                    break
            log(f"  {tag}: {found} found, {new} new")
    return added


def related_tags(tag: str, limit: int = 25) -> list[tuple[str, float]]:
    """Danbooru's tags that go with `tag` across the whole site, with how
    strongly (its cosine similarity, 0 to 1)."""
    query = urllib.parse.urlencode({"query": tag, "limit": limit})
    answer = json.loads(get(f"{BASE}/related_tag.json?{query}", API))
    found = []
    for entry in answer.get("related_tags", []) if isinstance(answer, dict) else []:
        name = (entry.get("tag") or {}).get("name")
        strength = entry.get("cosine_similarity")
        if name and name != tag and isinstance(strength, (int, float)):
            found.append((name, float(strength)))
    return found


def learn_related(db, tags: list[str], most: int, log=print) -> int:
    """Asks Danbooru for the related tags of those not asked yet (at most
    `most` this time). Returns how many tags were asked."""
    known = {row[0] for row in db.execute("SELECT DISTINCT tag FROM related_tags")}
    asked = 0
    for tag in tags:
        if tag in known:
            continue
        if asked == most:
            break
        try:
            pairs = related_tags(tag)
        except (OSError, ValueError) as error:
            log(f"  {tag}: {error}")
            continue
        # A row even without pairs, so the tag is not asked again.
        rows = pairs or [(tag, 0.0)]
        db.executemany("INSERT OR REPLACE INTO related_tags (tag, other, strength, fetched_at) VALUES (?, ?, ?, ?)",
                       [(tag, other, strength, pindb.now()) for other, strength in rows])
        db.commit()
        asked += 1
        log(f"  {tag}: {len(pairs)} related")
    return asked
