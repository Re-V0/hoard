# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""Candidates for the feed: posts from Danbooru that the user does not have,
found by the tags that are most typical of what they keep.

Polite on purpose: one API request per second, a few previews per second,
an honest User-Agent, and only the 360-pixel preview of each post, never
the file itself.
"""

import json
import math
import time
import urllib.parse
import urllib.request
from collections import Counter
from pathlib import Path

from . import db as pindb
from . import paths

SITE = "Danbooru"
BASE = "https://danbooru.donmai.us"
USER_AGENT = "pinfeed/0.1 (personal prototype)"
SKIPPED_EXTENSIONS = {"mp4", "webm", "zip", "swf"}

# Tags on a large share of all posts describe nothing in particular.
TOO_COMMON = 1_500_000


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


def get(url: str, limiter: Polite) -> bytes:
    limiter.wait()
    request = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(request, timeout=30) as response:
        return response.read()


def tag_counts(names: list[str]) -> dict[str, int]:
    """How many posts on the site carry each tag."""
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
    does not know, or one on most of its posts, says nothing."""
    kept = Counter(t for tags in kept_tags for t in set(tags))
    total = max(site_counts.values(), default=1) * 10
    scored = []
    for tag, count in kept.items():
        on_site = site_counts.get(tag, 0)
        if count < minimum or on_site <= 0 or on_site > TOO_COMMON or tag.lower() in blacklist:
            continue
        scored.append((count * math.log(total / on_site), tag))
    scored.sort(reverse=True)
    return [tag for _, tag in scored[:limit]]


def preview_url(post: dict) -> tuple[str, int, int] | None:
    """The 360-pixel preview (address, width, height), or None."""
    for variant in post.get("media_asset", {}).get("variants", []) or []:
        if variant.get("type") == "360x360" and variant.get("url"):
            return variant["url"], int(variant.get("width", 0)), int(variant.get("height", 0))
    if post.get("preview_file_url"):
        return post["preview_file_url"], 0, 0
    return None


def acceptable(post: dict, ratings: set[str], blacklist: set[str]) -> bool:
    if post.get("is_deleted") or post.get("is_banned") or not post.get("id"):
        return False
    if post.get("file_ext", "") in SKIPPED_EXTENSIONS:
        return False
    if post.get("rating") not in ratings:
        return False
    tags = set(post.get("tag_string", "").split())
    return not (tags & blacklist)


def search(tag: str, limit: int, page: int = 1) -> list[dict]:
    query = urllib.parse.urlencode({"tags": tag, "limit": limit, "page": page})
    return json.loads(get(f"{BASE}/posts.json?{query}", API))


def save_preview(url: str, post_id: str) -> Path:
    target_dir = paths.thumb_dir()
    target_dir.mkdir(parents=True, exist_ok=True)
    suffix = Path(urllib.parse.urlparse(url).path).suffix or ".jpg"
    target = target_dir / f"danbooru_{post_id}{suffix}"
    if not target.exists():
        data = get(url, IMAGES)
        partial = target.with_suffix(target.suffix + ".part")
        partial.write_bytes(data)
        partial.rename(target)
    return target


def fetch_candidates(db, queries: int, per_query: int, ratings: set[str], blacklist: set[str],
                     log=print) -> int:
    """Searches the site for the user's most typical tags and stores the
    posts it finds, with their previews. Returns how many were added."""
    kept = db.execute(
        "SELECT tags FROM images WHERE kind = 'library' OR id IN (SELECT image_id FROM feedback WHERE verdict = 1)"
    ).fetchall()
    kept_tags = [row[0].split() for row in kept if row[0]]
    names = sorted({t for tags in kept_tags for t in tags})
    if not names:
        log("nothing kept has tags yet; import the library first")
        return 0
    log(f"looking up {len(names)} tags on {SITE}")
    tags = distinctive_tags(kept_tags, tag_counts(names), blacklist, queries)
    log("searching for: " + ", ".join(tags))

    known = {row[0] for row in db.execute("SELECT post_id FROM images WHERE source = ?", (SITE,))}
    added = 0
    for tag in tags:
        posts = search(tag, per_query)
        for post in posts:
            post_id = str(post.get("id"))
            if post_id in known or not acceptable(post, ratings, blacklist):
                continue
            preview = preview_url(post)
            if not preview:
                continue
            try:
                thumb = save_preview(preview[0], post_id)
            except OSError as error:
                log(f"  preview of {post_id} failed: {error}")
                continue
            if pindb.add_image(db, kind="candidate", source=SITE, post_id=post_id, thumb_path=str(thumb),
                               post_url=f"{BASE}/posts/{post_id}", width=preview[1], height=preview[2],
                               tags=post.get("tag_string", ""), rating=post.get("rating", "")):
                added += 1
                known.add(post_id)
        db.commit()
        log(f"  {tag}: {len(posts)} found, {added} new so far")
    return added
