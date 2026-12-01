# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""The sites suggestions come from, as B.LAIR_QT knows them.

Three lists, in B.LAIR_QT's own format ({"name", "flavor", "baseUrl", ...}):
the built-in sites (sources.json, the same file as B.LAIR_QT's), the sites
added in B.LAIR_QT (read only), and HOARD's own. A later list wins on a name.

Each flavor asks its engine's API the way B.LAIR_QT's sources/*.cpp do and
turns the answer into a Post. A "python" source is a plugin of B.LAIR_QT's
kind - a .py file with build_search_request() and parse_response() - so the
same plugin serves both programs.
"""

import base64
import importlib.util
import json
import re
import urllib.parse
import xml.etree.ElementTree as ElementTree
from dataclasses import dataclass, field
from html import unescape
from pathlib import Path

from . import paths

FLAVORS = ("danbooru", "gelbooru", "gelbooru-html", "moebooru", "e621", "philomena", "shimmie", "szurubooru",
           "python")
PHILOMENA_MAX_PER_PAGE = 50
SHIMMIE_MAX_PER_PAGE = 100
# A gelbooru-html listing page holds this many posts, whatever is asked.
GELBOORU_HTML_PER_PAGE = 20


class SourceError(Exception):
    pass


@dataclass
class Source:
    name: str
    flavor: str
    base_url: str
    script_path: str = ""
    api_key: str = ""
    user_id: str = ""
    cookie: str = ""
    user_agent: str = ""
    origin: str = "built-in"  # or "B.LAIR_QT", "HOARD"

    @property
    def supported(self) -> bool:
        return self.flavor in FLAVORS

    def owns(self, url: str) -> bool:
        """Whether an address is the site's own server (or one under its
        name), so that the site's cookie may go there."""
        own = (urllib.parse.urlparse(self.base_url).hostname or "").removeprefix("www.")
        host = urllib.parse.urlparse(url).hostname or ""
        return bool(own) and (host == own or host.endswith("." + own))

    def headers(self, default_agent: str, url: str) -> dict:
        """What a request for `url` carries. The cookie goes to the site
        alone: its pictures may lie on anyone's server."""
        headers = {"User-Agent": self.user_agent or default_agent}
        if self.cookie and self.owns(url):
            headers["Cookie"] = self.cookie
        return headers


@dataclass
class Post:
    id: str
    tags: list[str]
    rating: str = ""        # g, s, q, e - or "" when the site does not say
    score: int = 0
    width: int = 0          # of the original
    height: int = 0
    preview_url: str = ""   # the best small picture: a sample if there is one
    file_url: str = ""
    source_url: str = ""
    post_url: str = ""
    extra: dict = field(default_factory=dict)

    @property
    def ext(self) -> str:
        return Path(urllib.parse.urlparse(self.file_url).path).suffix.lstrip(".").lower()

    def meta(self) -> str:
        return json.dumps({"score": self.score, "width": self.width, "height": self.height,
                           "source_url": self.source_url, "preview_url": self.preview_url, "ext": self.ext,
                           **{k: v for k, v in self.extra.items() if k != "deleted"}})


def _from_json(entry: dict, origin: str) -> Source | None:
    name, flavor, base = entry.get("name"), entry.get("flavor"), entry.get("baseUrl")
    if not name or not flavor or not base:
        return None
    return Source(name=name, flavor=flavor, base_url=base.rstrip("/"), script_path=entry.get("scriptPath", ""),
                  api_key=entry.get("apiKey", ""), user_id=entry.get("userId", ""), cookie=entry.get("cookie", ""),
                  user_agent=entry.get("userAgent", ""), origin=origin)


def _read_list(path: Path, origin: str) -> list[Source]:
    try:
        entries = json.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return []
    found = [_from_json(e, origin) for e in entries if isinstance(e, dict)]
    return [s for s in found if s]


def all_sources(builtin: Path | None = None, blairqt: Path | None = None, own: Path | None = None) -> list[Source]:
    by_name: dict[str, Source] = {}
    for path, origin in ((builtin or paths.BUILTIN_SOURCES, "built-in"),
                         (blairqt or paths.blairqt_custom_sources(), "B.LAIR_QT"),
                         (own or paths.custom_sources(), "HOARD")):
        for source in _read_list(path, origin):
            by_name[source.name] = source
    return list(by_name.values())


def find(name: str, sources: list[Source] | None = None) -> Source:
    for source in sources if sources is not None else all_sources():
        if source.name == name:
            return source
    raise SourceError(f"no site called {name!r}")


# --- ratings -------------------------------------------------------------

_RATINGS = {"g": "g", "general": "g", "s": "s", "safe": "s", "sensitive": "s",
            "q": "q", "questionable": "q", "e": "e", "explicit": "e",
            # Szurubooru's three.
            "sketchy": "q", "unsafe": "e"}


def rating(value) -> str:
    return _RATINGS.get(str(value or "").strip().lower(), "")


# --- the engines ---------------------------------------------------------

def _request(source: Source, tags: list[str], page: int, limit: int) -> tuple[str, dict]:
    """The address that asks a site for a page of posts, and any headers it
    needs - as B.LAIR_QT's sources/*.cpp build them."""
    base, joined = source.base_url, " ".join(tags)
    if source.flavor == "danbooru":
        query = {"tags": joined, "page": page, "limit": limit}
        if source.api_key and source.user_id:
            query |= {"login": source.user_id, "api_key": source.api_key}
        return f"{base}/posts.json?{urllib.parse.urlencode(query)}", {}
    if source.flavor == "gelbooru":
        query = {"page": "dapi", "s": "post", "q": "index", "json": 1, "tags": joined,
                 "pid": max(0, page - 1), "limit": limit}
        if source.api_key:
            query["api_key"] = source.api_key
        if source.user_id:
            query["user_id"] = source.user_id
        return f"{base}/index.php?{urllib.parse.urlencode(query)}", {}
    if source.flavor == "gelbooru-html":
        # No API: the listing page itself. An empty search lists nothing,
        # "all" everything.
        query = {"page": "post", "s": "list", "tags": joined.strip() or "all",
                 "pid": max(0, page - 1) * GELBOORU_HTML_PER_PAGE}
        return f"{base}/index.php?{urllib.parse.urlencode(query)}", {}
    if source.flavor == "moebooru":
        return f"{base}/post.json?{urllib.parse.urlencode({'tags': joined, 'page': page, 'limit': limit})}", {}
    if source.flavor == "e621":
        query = {"tags": joined, "page": page, "limit": limit}
        if source.api_key and source.user_id:
            query |= {"login": source.user_id, "api_key": source.api_key}
        return f"{base}/posts.json?{urllib.parse.urlencode(query)}", {}
    if source.flavor == "philomena":
        # Philomena's tags have spaces where boorus have underscores.
        words = ", ".join(t.replace("_", " ") for t in tags) or "*"
        query = {"q": words, "page": page, "per_page": min(limit, PHILOMENA_MAX_PER_PAGE)}
        if source.api_key:
            query["key"] = source.api_key
        return f"{base}/api/v1/json/search/images?{urllib.parse.urlencode(query)}", {}
    if source.flavor == "shimmie":
        query = {"q": "api/danbooru/find_posts", "tags": joined, "page": max(1, page),
                 "limit": min(limit, SHIMMIE_MAX_PER_PAGE)}
        return f"{base}/index.php?{urllib.parse.urlencode(query)}", {}
    if source.flavor == "szurubooru":
        query = {"query": joined, "offset": max(0, (page - 1) * limit), "limit": limit}
        # The API wants this on every request.
        headers = {"Accept": "application/json"}
        if source.api_key and source.user_id:
            token = base64.b64encode(f"{source.user_id}:{source.api_key}".encode()).decode()
            headers["Authorization"] = f"Token {token}"
        return f"{base}/api/posts/?{urllib.parse.urlencode(query)}", headers
    raise SourceError(f"{source.name}: HOARD cannot search {source.flavor} sites")


def _search_url(source: Source, tags: list[str], page: int, limit: int) -> str:
    return _request(source, tags, page, limit)[0]


def _danbooru(o: dict, base: str) -> Post:
    preview = ""
    for variant in (o.get("media_asset") or {}).get("variants") or []:
        if variant.get("type") == "360x360":
            preview = variant.get("url", "")
    return Post(id=str(o.get("id", "")), tags=o.get("tag_string", "").split(), rating=rating(o.get("rating")),
                score=int(o.get("score") or 0), width=int(o.get("image_width") or 0),
                height=int(o.get("image_height") or 0),
                preview_url=preview or o.get("large_file_url") or o.get("preview_file_url") or "",
                file_url=o.get("file_url") or "", source_url=o.get("source") or "",
                post_url=f"{base}/posts/{o.get('id')}",
                extra={"deleted": bool(o.get("is_deleted") or o.get("is_banned"))})


def _gelbooru(a: dict, base: str) -> Post:
    a = {k: ("true" if v is True else "false" if v is False else "" if v is None else str(v)) for k, v in a.items()}
    post_id = a.get("id", "")
    directory, image, digest = a.get("directory", ""), a.get("image", ""), a.get("hash", "")
    # Thumbnails and samples are named after the image file, not "hash"
    # (they differ on TBIB) - as B.LAIR_QT's GelbooruSource.
    stem = Path(image).stem or digest
    file_url = a.get("file_url", "")
    if not file_url and directory and image:
        file_url = f"{base}/images/{directory}/{image}"
    sample = a.get("sample_url", "")
    if not sample and a.get("sample") in ("true", "1") and directory and stem:
        sample = f"{base}/samples/{directory}/sample_{stem}.jpg"
    preview = a.get("preview_url", "")
    if not preview and directory and stem:
        preview = f"{base}/thumbnails/{directory}/thumbnail_{stem}.jpg"
    return Post(id=post_id, tags=unescape(a.get("tags", "")).split(), rating=rating(a.get("rating")),
                score=int(float(a.get("score") or 0)), width=int(float(a.get("width") or 0)),
                height=int(float(a.get("height") or 0)), preview_url=sample or preview or file_url,
                file_url=file_url, source_url=a.get("source", ""),
                post_url=f"{base}/index.php?page=post&s=view&id={post_id}")


def _moebooru(o: dict, base: str) -> Post:
    return Post(id=str(o.get("id", "")), tags=(o.get("tags") or "").split(), rating=rating(o.get("rating")),
                score=int(o.get("score") or 0), width=int(o.get("width") or 0), height=int(o.get("height") or 0),
                preview_url=o.get("sample_url") or o.get("preview_url") or "", file_url=o.get("file_url") or "",
                source_url=o.get("source") or "", post_url=f"{base}/post/show/{o.get('id')}")


def _e621(o: dict, base: str) -> Post:
    """e621's posts, in both its answers: the one B.LAIR_QT was written for
    ({"posts": [...]}, "file"/"preview"/"sample", tags by category) and the
    one it gives since late 2026 (a bare list, "files" with "original",
    "preview" and "sample", tags as one list, the score under "stats")."""
    raw_tags = o.get("tags") or []
    if isinstance(raw_tags, dict):
        tags = [t for group in raw_tags.values() if isinstance(group, list) for t in group]
    else:
        tags = [t for t in raw_tags if isinstance(t, str)]
    files = o.get("files") or {}
    original = files.get("original") or o.get("file") or {}
    preview = files.get("preview") or o.get("preview") or {}
    sample = files.get("sample") or o.get("sample") or {}

    def address(part: dict) -> str:
        return part.get("url") or part.get("jpg") or part.get("webp") or ""

    # The small picture when it is big enough for the board, else the sample.
    small = address(preview) if max(int(preview.get("width") or 0), int(preview.get("height") or 0)) >= 360 else ""
    score = (o.get("stats") or {}).get("score") or o.get("score") or {}
    sources = o.get("sources") or []
    return Post(id=str(o.get("id", "")), tags=tags, rating=rating(o.get("rating")),
                score=int(score.get("total") or 0) if isinstance(score, dict) else int(score or 0),
                width=int(original.get("width") or 0), height=int(original.get("height") or 0),
                preview_url=small or address(sample) or address(preview), file_url=address(original),
                source_url=sources[0] if sources else "", post_url=f"{base}/posts/{o.get('id')}",
                extra={"deleted": bool((o.get("flags") or {}).get("deleted"))})


_PHILOMENA_RATINGS = {"safe": "g", "suggestive": "s", "questionable": "q", "explicit": "e",
                      "grimdark": "e", "grotesque": "e", "semi-grimdark": "q"}


def _philomena(o: dict, base: str) -> Post:
    raw = o.get("tags") or []
    found = [_PHILOMENA_RATINGS[t] for t in raw if t in _PHILOMENA_RATINGS]
    order = "gsqe"
    worst = max(found, key=order.index) if found else ""
    representations = o.get("representations") or {}
    return Post(id=str(o.get("id", "")), tags=[t.replace(" ", "_") for t in raw], rating=worst,
                score=int(o.get("score") or 0), width=int(o.get("width") or 0), height=int(o.get("height") or 0),
                preview_url=representations.get("medium") or representations.get("thumb") or "",
                file_url=o.get("view_url") or "", source_url=o.get("source_url") or "",
                post_url=f"{base}/images/{o.get('id')}")


def _shimmie(a: dict, base: str) -> Post:
    # The API has no ratings or scores: "?" and 0.
    file_url = a.get("file_url", "")
    ext = Path(a.get("file_name", "")).suffix.lstrip(".").lower()
    return Post(id=a.get("id", ""), tags=unescape(a.get("tags", "")).split(),
                rating="" if a.get("rating") == "?" else rating(a.get("rating")),
                score=int(float(a.get("score") or 0)), width=int(float(a.get("width") or 0)),
                height=int(float(a.get("height") or 0)), preview_url=a.get("preview_url") or file_url,
                file_url=file_url, source_url=a.get("source", ""), post_url=f"{base}/index.php?q=post/view/{a.get('id')}",
                extra={"ext": ext} if ext else {})


def _szurubooru(o: dict, base: str) -> Post:
    root = base.rstrip("/") + "/"
    tags = [(t.get("names") or [""])[0] for t in o.get("tags") or [] if t.get("names")]
    content, thumb = o.get("contentUrl") or "", o.get("thumbnailUrl") or ""
    file_url = urllib.parse.urljoin(root, content) if content else ""
    return Post(id=str(o.get("id", "")), tags=tags, rating=rating(o.get("safety")), score=int(o.get("score") or 0),
                width=int(o.get("canvasWidth") or 0), height=int(o.get("canvasHeight") or 0),
                preview_url=urllib.parse.urljoin(root, thumb) if thumb else file_url, file_url=file_url,
                source_url=o.get("source") or "", post_url=f"{base}/post/{o.get('id')}")


_HTML_LINK = re.compile(r"""<a\b[^>]*href\s*=\s*["'][^"']*s=view&(?:amp;)?id=(\d+)[^"']*["'][^>]*>\s*(<img\b[^>]*>)""",
                        re.IGNORECASE)


def _attribute(tag: str, name: str) -> str:
    match = re.search(rf"""\b{name}\s*=\s*("([^"]*)"|'([^']*)')""", tag, re.IGNORECASE)
    if not match:
        return ""
    return match.group(2) if match.group(2) is not None else match.group(3)


def image_for_thumbnail(thumbnail: str) -> str:
    """".../thumbnails/<dir>/thumbnail_<name>" -> ".../images/<dir>/<name>",
    as B.LAIR_QT's GelbooruHtmlSource derives it; booru.org keeps its images
    on another host."""
    parts = urllib.parse.urlsplit(thumbnail)
    match = re.match(r"^(.*?)/thumbnails/+(\d+)/thumbnail_([^/]+)$", parts.path)
    if not match:
        return ""
    if parts.hostname == "thumbs.booru.org":
        return urllib.parse.urlunsplit((parts.scheme, "img.booru.org",
                                        f"{match.group(1)}//images/{match.group(2)}/{match.group(3)}", "", ""))
    return urllib.parse.urlunsplit((parts.scheme, parts.netloc,
                                    f"{match.group(1)}/images/{match.group(2)}/{match.group(3)}", "", ""))


def _gelbooru_html(page: str, base: str) -> list[Post]:
    posts, seen = [], set()
    root = base.rstrip("/") + "/"
    for post_id, image in _HTML_LINK.findall(page):
        src = unescape(_attribute(image, "src"))
        if not src or post_id in seen:
            continue
        seen.add(post_id)
        preview = urllib.parse.urljoin(root, src)
        tags, score, grade = [], 0, ""
        # " tag tag  score:0 rating:Safe"
        for word in unescape(_attribute(image, "title")).split():
            if word.startswith("score:"):
                score = int(word[6:]) if word[6:].lstrip("-").isdigit() else 0
            elif word.startswith("rating:"):
                grade = rating(word[7:])
            else:
                tags.append(word)
        posts.append(Post(id=post_id, tags=tags, rating=grade, score=score, preview_url=preview,
                          file_url=image_for_thumbnail(preview),
                          post_url=f"{base}/index.php?page=post&s=view&id={post_id}"))
    return posts


def _each(entries, read, base: str) -> list[Post]:
    """Every post that can be read: one the site got wrong costs itself,
    not the page. An answer that is no list is the site's refusal."""
    if not isinstance(entries, list):
        reason = entries.get("message") or entries.get("error") if isinstance(entries, dict) else None
        raise SourceError(str(reason or "the site's answer is not a list of posts"))
    posts = []
    for entry in entries:
        try:
            posts.append(read(entry, base))
        except (AttributeError, KeyError, TypeError, ValueError):
            continue
    return posts


def _xml_posts(text: bytes) -> list[dict]:
    try:
        return [dict(e.attrib) for e in ElementTree.fromstring(text).iter("post")]
    except ElementTree.ParseError as error:  # a SyntaxError, not a ValueError
        raise SourceError(f"the site's answer is broken XML: {error}") from error


def parse(source: Source, body: bytes) -> list[Post]:
    base = source.base_url
    if source.flavor == "gelbooru-html":
        return _gelbooru_html(body.decode("utf-8", "replace"), base)
    if source.flavor == "shimmie":
        text = body.strip()
        if not text.startswith(b"<"):
            return []
        return _each([a for a in _xml_posts(text) if a.get("id") and a.get("file_url")], _shimmie, base)
    if source.flavor == "gelbooru":
        text = body.strip()
        # Some mirrors ignore json=1 and answer with XML.
        if text.startswith(b"<"):
            if not text.startswith((b"<?xml", b"<posts")):
                return []
            return _each(_xml_posts(text), _gelbooru, base)
        data = json.loads(text or b"[]")
        if isinstance(data, dict):
            data = data.get("post", data.get("posts", []))
            data = [data] if isinstance(data, dict) else data
        return _each(data or [], _gelbooru, base)
    data = json.loads(body or b"[]")
    if source.flavor == "danbooru":
        return _each(data, _danbooru, base)
    if source.flavor == "moebooru":
        return _each(data, _moebooru, base)
    if source.flavor == "e621":
        return _each(data.get("posts", data) if isinstance(data, dict) else data, _e621, base)
    if source.flavor == "philomena":
        return _each(data.get("images", data) if isinstance(data, dict) else data, _philomena, base)
    if source.flavor == "szurubooru":
        return _each(data.get("results", data) if isinstance(data, dict) else data, _szurubooru, base)
    raise SourceError(f"{source.name}: HOARD cannot read {source.flavor} sites")


# --- plugins -------------------------------------------------------------

def load_plugin(script: str):
    path = Path(script).expanduser()
    if not path.is_file():
        raise SourceError(f"the plugin {path} is not there")
    spec = importlib.util.spec_from_file_location(f"hoard_plugin_{abs(hash(str(path)))}", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    for needed in ("build_search_request", "parse_response"):
        if not callable(getattr(module, needed, None)):
            raise SourceError(f"the plugin {path.name} has no {needed}()")
    return module


def _plugin_post(d: dict) -> Post:
    tags = d.get("tags") or []
    if isinstance(tags, str):
        tags = tags.split()
    return Post(id=str(d.get("id", "")), tags=list(tags), rating=rating(d.get("rating")),
                score=int(d.get("score") or 0), width=int(d.get("width") or 0), height=int(d.get("height") or 0),
                preview_url=d.get("sample_url") or d.get("preview_url") or "", file_url=d.get("file_url") or "",
                source_url=d.get("source_url") or "", post_url=d.get("post_page_url") or "")


# --- searching -------------------------------------------------------------

def search(source: Source, tags: list[str], page: int, limit: int, get) -> list[Post]:
    """One page of posts with all of `tags`. `get(url, headers)` fetches."""
    if source.flavor == "python":
        plugin = load_plugin(source.script_path)
        request = plugin.build_search_request(source.base_url, " ".join(tags), page, limit)
        headers = dict(request.get("headers") or {})
        body = get(request["url"], headers)
        return [_plugin_post(d) for d in plugin.parse_response(body.decode("utf-8", "replace"), source.base_url)
                if d.get("id") and d.get("file_url")]
    if not source.supported:
        raise SourceError(f"{source.name}: HOARD cannot search {source.flavor} sites")
    url, headers = _request(source, tags, page, limit)
    return parse(source, get(url, headers))
