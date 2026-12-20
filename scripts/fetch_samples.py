#!/usr/bin/env python3
"""Fetch public-domain / restriction-free audio samples into music/samples/.

Sources
    samplelib.com  generated test audio, "do whatever you want" license
    fixtures       tiny open-source test files from mutagen / TagLib
    archive.org    public-domain / CC0 audio (best effort; may be unreachable)

Naming
    <format>_<source>_<detail>.<ext>, e.g.

        flac_samplelib_15s-tags.flac
        mp3_samplelib_15s-cbr-320kbps.mp3
        wav_samplelib_3s-96khz.wav
        m4a_archive_<item>_<track>.m4a

    Format comes first so a directory listing groups by container/codec.

Every download is appended to manifest.jsonl (url, license, sha256, bytes).
The directory is intentionally git-ignored; see .gitignore.

Usage
    python scripts/fetch_samples.py                     # both sources
    python scripts/fetch_samples.py --source samplelib  # skip fixtures/archive.org
    python scripts/fetch_samples.py --source fixtures   # AIFF/WMA/ASF/APE/MKV only
    python scripts/fetch_samples.py --formats flac,mp3
    python scripts/fetch_samples.py --dry-run
    python scripts/fetch_samples.py --dest D:/samples   # keep out of music/

No third-party dependencies. Honors HTTPS_PROXY / HTTP_PROXY.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import socket
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path
from typing import Iterable, Optional

USER_AGENT = "SoundBridge-sample-fetcher/1.0 (+https://github.com/wt159/SoundBridge)"
SAMPLELIB_BASE = "https://samplelib.com"
ARCHIVE_BASE = "https://archive.org"
SAMPLELIB_LICENSE = "https://samplelib.com/license.html (free, no restrictions)"

# Formats the SDK extractor registry knows about; also used to filter archive files.
AUDIO_EXTS = (
    ".wav", ".aac", ".mp3", ".flac", ".m4a", ".ogg",
    ".aiff", ".asf", ".ape", ".mkv", ".wma",
)

# Order matters: prefer lossless originals, then compressed derivatives.
ARCHIVE_PREFERENCE = [
    ".flac", ".wav", ".ape", ".m4a", ".aac", ".ogg", ".mp3", ".wma", ".asf", ".aiff", ".mkv",
]

# Public-domain collections first; the licenseurl query is the generic fallback.
ARCHIVE_QUERIES = [
    "collection:(musopen) AND mediatype:(audio)",
    "collection:(78rpm) AND mediatype:(audio)",
    "mediatype:(audio) AND licenseurl:(*publicdomain*)",
]


@dataclass(frozen=True)
class FixtureFile:
    fmt: str
    variant: str
    url: str
    license: str


# Small test fixtures from open-source projects. These are deliberately tiny so
# the whole set stays well under a megabyte even on a slow connection.
MUTAGEN_LICENSE = "mutagen test data (GPL-2.0-or-later)"
TAGLIB_LICENSE = "TagLib test data (LGPL-2.1 / MPL-2.0)"
MUTAGEN_RAW = "https://raw.githubusercontent.com/quodlibet/mutagen/main/tests/data/"
TAGLIB_RAW = "https://raw.githubusercontent.com/taglib/taglib/master/tests/data/"

# Formats outside AUDIO_EXTS (amr / opus / au / nsp / w64 / wsig) are tracked
# in issue #517. Do not add them here until ExtractorFactory registers a real
# decode path; a sniffable magic is not the same as support.

FIXTURE_FILES = [
    # AIFF: 8 kHz mono, 11 kHz mono, and 48 kHz stereo. A 4-channel AIFF was
    # rejected by AIFFExtractor, so it is not part of the catalog.
    FixtureFile("aiff", "8k-1ch-1s-silence", MUTAGEN_RAW + "8k-1ch-1s-silence.aif",
                MUTAGEN_LICENSE),
    FixtureFile("aiff", "11k-1ch-2s-silence", MUTAGEN_RAW + "11k-1ch-2s-silence.aif",
                MUTAGEN_LICENSE),
    FixtureFile("aiff", "48k-2ch-s16-silence", MUTAGEN_RAW + "48k-2ch-s16-silence.aif",
                MUTAGEN_LICENSE),
    # WMA / ASF share the ASF container; one file per extension exercises both
    # registry entries (.wma and .asf). silence-1.wma is the one verified to
    # decode through ASFExtractor, so it backs the .asf entry too.
    FixtureFile("wma", "silence-1", TAGLIB_RAW + "silence-1.wma", TAGLIB_LICENSE),
    FixtureFile("wma", "silence-2", MUTAGEN_RAW + "silence-2.wma", MUTAGEN_LICENSE),
    FixtureFile("wma", "silence-3", MUTAGEN_RAW + "silence-3.wma", MUTAGEN_LICENSE),
    FixtureFile("asf", "silence-1", TAGLIB_RAW + "silence-1.wma", TAGLIB_LICENSE),
    # APE: a real Monkey's Audio 3.99 stream, not just a header.
    FixtureFile("ape", "mac-399", TAGLIB_RAW + "mac-399.ape", TAGLIB_LICENSE),
    # MKV: audio-only Matroska used by TagLib's own tests.
    FixtureFile("mkv", "no-tags", TAGLIB_RAW + "no-tags.mka", TAGLIB_LICENSE),
]


@dataclass(frozen=True)
class SampleFile:
    fmt: str
    variant: str
    path: str


SAMPLELIB_FILES = [
    # MP3: durations, bitrate modes, tag variants.
    SampleFile("mp3", "3s", "/mp3/sample-3s.mp3"),
    SampleFile("mp3", "15s", "/mp3/sample-15s.mp3"),
    SampleFile("mp3", "30s", "/mp3/sample-30s.mp3"),
    SampleFile("mp3", "15s-cbr-64kbps", "/mp3/sample-15s-cbr-64kbps.mp3"),
    SampleFile("mp3", "15s-cbr-128kbps", "/mp3/sample-15s-cbr-128kbps.mp3"),
    SampleFile("mp3", "15s-cbr-192kbps", "/mp3/sample-15s-cbr-192kbps.mp3"),
    SampleFile("mp3", "15s-cbr-320kbps", "/mp3/sample-15s-cbr-320kbps.mp3"),
    SampleFile("mp3", "15s-vbr-v0", "/mp3/sample-15s-vbr-v0.mp3"),
    SampleFile("mp3", "15s-vbr-v2", "/mp3/sample-15s-vbr-v2.mp3"),
    SampleFile("mp3", "15s-id3v2", "/mp3/sample-15s-id3v2.mp3"),
    SampleFile("mp3", "15s-id3v1", "/mp3/sample-15s-id3v1.mp3"),
    SampleFile("mp3", "15s-no-tags", "/mp3/sample-15s-no-tags.mp3"),
    SampleFile("mp3", "speech-1m", "/mp3/sample-speech-1m.mp3"),
    # WAV: sample rates and channel layouts.
    SampleFile("wav", "3s", "/wav/sample-3s.wav"),
    SampleFile("wav", "15s", "/wav/sample-15s.wav"),
    SampleFile("wav", "3s-8khz", "/wav/sample-3s-8khz.wav"),
    SampleFile("wav", "3s-16khz", "/wav/sample-3s-16khz.wav"),
    SampleFile("wav", "3s-48khz", "/wav/sample-3s-48khz.wav"),
    SampleFile("wav", "3s-96khz", "/wav/sample-3s-96khz.wav"),
    SampleFile("wav", "3s-stereo", "/wav/sample-3s-stereo.wav"),
    # FLAC: bit depth, rate, compression level, tags.
    SampleFile("flac", "3s", "/flac/sample-3s.flac"),
    SampleFile("flac", "15s", "/flac/sample-15s.flac"),
    SampleFile("flac", "3s-24bit-96khz", "/flac/sample-3s-24bit-96khz.flac"),
    SampleFile("flac", "3s-48khz", "/flac/sample-3s-48khz.flac"),
    SampleFile("flac", "3s-mono", "/flac/sample-3s-mono.flac"),
    SampleFile("flac", "15s-tags", "/flac/sample-15s-tags.flac"),
    SampleFile("flac", "15s-level0", "/flac/sample-15s-level0.flac"),
    SampleFile("flac", "15s-level8", "/flac/sample-15s-level8.flac"),
    # M4A: AAC bitrates, ALAC, moov placement, tags.
    SampleFile("m4a", "3s", "/m4a/sample-3s.m4a"),
    SampleFile("m4a", "15s", "/m4a/sample-15s.m4a"),
    SampleFile("m4a", "15s-64kbps", "/m4a/sample-15s-64kbps.m4a"),
    SampleFile("m4a", "15s-256kbps", "/m4a/sample-15s-256kbps.m4a"),
    SampleFile("m4a", "3s-mono", "/m4a/sample-3s-mono.m4a"),
    SampleFile("m4a", "15s-alac", "/m4a/sample-15s-alac.m4a"),
    SampleFile("m4a", "15s-tags", "/m4a/sample-15s-tags.m4a"),
    SampleFile("m4a", "15s-moov-at-end", "/m4a/sample-15s-moov-at-end.m4a"),
    # OGG: Vorbis quality levels plus Opus-in-OGG.
    SampleFile("ogg", "3s", "/ogg/sample-3s.ogg"),
    SampleFile("ogg", "15s", "/ogg/sample-15s.ogg"),
    SampleFile("ogg", "15s-q0", "/ogg/sample-15s-q0.ogg"),
    SampleFile("ogg", "15s-q8", "/ogg/sample-15s-q8.ogg"),
    SampleFile("ogg", "3s-mono", "/ogg/sample-3s-mono.ogg"),
    SampleFile("ogg", "15s-tags", "/ogg/sample-15s-tags.ogg"),
    # Note: /ogg/sample-3s-opus.ogg is intentionally omitted. The OGG extractor
    # sniffs OpusHead, but libvorbisfile cannot decode Opus, so sdk_media_smoke
    # fails on it. Opus is not a registered extension in ExtractorFactory either.
    # AAC: ADTS streams, bitrates, rates.
    SampleFile("aac", "3s", "/aac/sample-3s.aac"),
    SampleFile("aac", "15s", "/aac/sample-15s.aac"),
    SampleFile("aac", "15s-64kbps", "/aac/sample-15s-64kbps.aac"),
    SampleFile("aac", "15s-256kbps", "/aac/sample-15s-256kbps.aac"),
    SampleFile("aac", "3s-mono", "/aac/sample-3s-mono.aac"),
    SampleFile("aac", "3s-48khz", "/aac/sample-3s-48khz.aac"),
]


def init_console() -> None:
    """Make Windows consoles print UTF-8 file names without mojibake."""
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass


def human_bytes(count: float) -> str:
    for unit in ("B", "KB", "MB", "GB"):
        if abs(count) < 1024.0 or unit == "GB":
            return f"{count:.1f} {unit}" if unit != "B" else f"{int(count)} B"
        count /= 1024.0
    return f"{count:.1f} GB"


def slug(text: str, limit: int = 48) -> str:
    cleaned = re.sub(r"[^A-Za-z0-9._-]+", "-", text).strip("-._")
    return (cleaned or "file")[:limit]


def parse_formats(raw: str) -> Optional[set]:
    if not raw:
        return None
    return {part.strip().lower().lstrip(".") for part in raw.split(",") if part.strip()}


def open_url(url: str, timeout: float, retries: int = 3):
    """urlopen with a few retries; permanent 4xx responses are not retried."""
    last_error: Optional[BaseException] = None
    for attempt in range(retries):
        try:
            request = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
            return urllib.request.urlopen(request, timeout=timeout)
        except urllib.error.HTTPError as exc:
            last_error = exc
            if exc.code in (400, 401, 403, 404):
                break
        except (urllib.error.URLError, TimeoutError, socket.timeout, OSError) as exc:
            last_error = exc
        if attempt + 1 < retries:
            time.sleep(1.5 ** attempt)
    assert last_error is not None
    raise last_error


def download_file(url: str, dest: Path, timeout: float, force: bool,
                  dry_run: bool) -> tuple:
    """Download one file. Returns (status, bytes, sha256)."""
    if dest.exists() and not force:
        return "skip", dest.stat().st_size, None
    if dry_run:
        return "plan", None, None

    dest.parent.mkdir(parents=True, exist_ok=True)
    part = dest.with_name(dest.name + ".part")
    digest = hashlib.sha256()
    written = 0
    try:
        with open_url(url, timeout) as response, open(part, "wb") as handle:
            expected = response.headers.get("Content-Length")
            while True:
                chunk = response.read(256 * 1024)
                if not chunk:
                    break
                handle.write(chunk)
                digest.update(chunk)
                written += len(chunk)
        if expected is not None and int(expected) != written:
            raise IOError(f"size mismatch: expected {expected}, got {written}")
        part.replace(dest)
    except BaseException:
        try:
            part.unlink()
        except OSError:
            pass
        raise
    return "ok", written, digest.hexdigest()


def append_manifest(dest: Path, entry: dict) -> None:
    dest.mkdir(parents=True, exist_ok=True)
    with open(dest / "manifest.jsonl", "a", encoding="utf-8") as handle:
        handle.write(json.dumps(entry, ensure_ascii=False, sort_keys=True) + "\n")


def write_readme(dest: Path) -> None:
    readme = dest / "README.md"
    if readme.exists():
        return
    readme.write_text(
        "# Local audio samples\n\n"
        "Generated by `scripts/fetch_samples.py`; this directory is git-ignored on purpose.\n\n"
        "## Naming\n\n"
        "`<format>_<source>_<detail>.<ext>` — format first, so a listing groups by codec:\n\n"
        "```\n"
        "flac_samplelib_15s-tags.flac\n"
        "mp3_samplelib_15s-cbr-320kbps.mp3\n"
        "wav_samplelib_3s-96khz.wav\n"
        "m4a_archive_<item>_<track>.m4a\n"
        "```\n\n"
        "## Sources and licenses\n\n"
        "- **samplelib.com** — generated test audio, explicitly free of restrictions:\n"
        "  <https://samplelib.com/license.html>\n"
        "- **fixtures** — small open-source test files: mutagen (GPL-2.0-or-later)\n"
        "  and TagLib (LGPL-2.1 / MPL-2.0). Per-file URL and license are in\n"
        "  `manifest.jsonl`.\n"
        "- **archive.org** — public-domain / CC0 items only. The exact license URL and\n"
        "  source page for every file is recorded in `manifest.jsonl`.\n\n"
        "`sdk_media_smoke` scans `music/` recursively, so every file here is also decoded\n"
        "by that test locally.\n",
        encoding="utf-8",
    )


def fetch_samplelib(dest: Path, args, formats: Optional[set], budget: dict) -> int:
    """Returns the number of successful downloads."""
    downloaded = 0
    for index, item in enumerate(SAMPLELIB_FILES, 1):
        if formats is not None and item.fmt not in formats:
            continue
        url = SAMPLELIB_BASE + item.path
        name = f"{item.fmt}_samplelib_{slug(item.variant)}.{item.fmt}"
        target = dest / name
        print(f"[{index:02d}/{len(SAMPLELIB_FILES)}] {name}", flush=True)
        try:
            status, size, sha = download_file(url, target, args.timeout, args.force,
                                              args.dry_run)
        except (urllib.error.URLError, TimeoutError, socket.timeout, OSError, IOError) as exc:
            print(f"  [fail] {url} -> {exc}", flush=True)
            continue

        if status == "ok":
            downloaded += 1
            budget["bytes"] += size
            append_manifest(dest, {
                "file": name,
                "source": "samplelib",
                "url": url,
                "license": SAMPLELIB_LICENSE,
                "bytes": size,
                "sha256": sha,
                "fetched_utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
            })
            print(f"  [ok] {human_bytes(size)}", flush=True)
        else:
            print(f"  [{status}]", flush=True)
    return downloaded


def fetch_fixtures(dest: Path, args, formats: Optional[set], budget: dict) -> int:
    """Returns the number of successful downloads."""
    downloaded = 0
    for index, item in enumerate(FIXTURE_FILES, 1):
        if formats is not None and item.fmt not in formats:
            continue
        name = f"{item.fmt}_fixtures_{slug(item.variant)}.{item.fmt}"
        target = dest / name
        print(f"[fixture {index:02d}/{len(FIXTURE_FILES)}] {name}", flush=True)
        try:
            status, size, sha = download_file(item.url, target, args.timeout, args.force,
                                              args.dry_run)
        except (urllib.error.URLError, TimeoutError, socket.timeout, OSError, IOError) as exc:
            print(f"  [fail] {item.url} -> {exc}", flush=True)
            continue

        if status == "ok":
            downloaded += 1
            budget["bytes"] += size
            append_manifest(dest, {
                "file": name,
                "source": "fixtures",
                "url": item.url,
                "license": item.license,
                "bytes": size,
                "sha256": sha,
                "fetched_utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
            })
            print(f"  [ok] {human_bytes(size)}", flush=True)
        else:
            print(f"  [{status}]", flush=True)
    return downloaded


def archive_search(query: str, rows: int, timeout: float) -> list:
    params = [
        ("q", query),
        ("fl[]", "identifier"),
        ("fl[]", "title"),
        ("fl[]", "licenseurl"),
        ("rows", str(rows)),
        ("page", "1"),
        ("output", "json"),
    ]
    url = ARCHIVE_BASE + "/advancedsearch.php?" + urllib.parse.urlencode(params)
    with open_url(url, timeout, retries=2) as response:
        payload = json.load(response)
    return payload.get("response", {}).get("docs", [])


def archive_metadata(identifier: str, timeout: float) -> dict:
    url = ARCHIVE_BASE + "/metadata/" + urllib.parse.quote(identifier, safe="")
    with open_url(url, timeout, retries=2) as response:
        return json.load(response)


def archive_license_ok(meta: dict) -> bool:
    metadata = meta.get("metadata", {}) or {}
    license_url = metadata.get("licenseurl") or ""
    if isinstance(license_url, list):
        license_url = license_url[0] if license_url else ""
    license_url = str(license_url).lower()
    if "publicdomain" in license_url or "/zero/" in license_url or "/mark/" in license_url:
        return True

    collections = metadata.get("collection") or []
    if isinstance(collections, str):
        collections = [collections]
    lowered = {str(item).lower() for item in collections}
    return "musopen" in lowered or "78rpm" in lowered


def archive_tracks(meta: dict, max_bytes: int, limit: int,
                   formats: Optional[set]) -> list:
    candidates = []
    for entry in meta.get("files", []):
        name = str(entry.get("name", ""))
        ext = Path(name).suffix.lower()
        if ext not in AUDIO_EXTS:
            continue
        if formats is not None and ext.lstrip(".") not in formats:
            continue
        try:
            size = int(entry.get("size", 0))
        except (TypeError, ValueError):
            size = 0
        if size <= 0 or size > max_bytes:
            continue
        rank = ARCHIVE_PREFERENCE.index(ext) if ext in ARCHIVE_PREFERENCE else len(ARCHIVE_PREFERENCE)
        original = 0 if str(entry.get("source", "")).lower() == "original" else 1
        candidates.append((rank, original, size, name))

    candidates.sort()
    return [{"name": name, "size": size, "ext": Path(name).suffix.lower()}
            for _, _, size, name in candidates[:limit]]


def fetch_archive(dest: Path, args, formats: Optional[set], budget: dict) -> tuple:
    """Returns (downloaded, unreachable)."""
    if args.dry_run:
        print("[plan] archive.org queries:", flush=True)
        for query in ARCHIVE_QUERIES:
            print(f"  {query}", flush=True)
        return 0, False

    downloaded = 0
    items_done = 0
    seen = set()

    for query in ARCHIVE_QUERIES:
        if items_done >= args.archive_items:
            break
        try:
            docs = archive_search(query, args.archive_items * 4, args.timeout)
        except urllib.error.HTTPError as exc:
            print(f"[warn] archive query rejected ({exc.code}); trying next.", flush=True)
            continue
        except (urllib.error.URLError, TimeoutError, socket.timeout, OSError, ValueError) as exc:
            print(f"[warn] archive.org unreachable ({exc}); skipping.", flush=True)
            print("       Set HTTPS_PROXY/HTTP_PROXY if you normally need a proxy.", flush=True)
            return downloaded, True

        for doc in docs:
            if items_done >= args.archive_items:
                break
            identifier = str(doc.get("identifier", ""))
            if not identifier or identifier in seen:
                continue
            seen.add(identifier)

            try:
                meta = archive_metadata(identifier, args.timeout)
            except (urllib.error.URLError, TimeoutError, socket.timeout, OSError,
                    ValueError) as exc:
                print(f"[warn] metadata {identifier}: {exc}", flush=True)
                continue
            if not archive_license_ok(meta):
                print(f"[skip] {identifier}: no public-domain/CC0 evidence", flush=True)
                continue

            tracks = archive_tracks(meta, int(args.max_mb * 1024 * 1024),
                                    args.tracks_per_item, formats)
            if not tracks:
                print(f"[skip] {identifier}: no suitable audio files", flush=True)
                continue

            item_license = (meta.get("metadata", {}) or {}).get(
                "licenseurl", ARCHIVE_BASE + "/details/" + identifier)
            if isinstance(item_license, list):
                item_license = item_license[0] if item_license else ""

            got_any = False
            for track in tracks:
                if budget["bytes"] + track["size"] > budget["limit"]:
                    print(f"[stop] total budget {human_bytes(budget['limit'])} reached", flush=True)
                    return downloaded, False

                name = (f"{track['ext'].lstrip('.')}_archive_"
                        f"{slug(identifier)}_{slug(track['name'])}")
                target = dest / name
                url = (ARCHIVE_BASE + "/download/" + urllib.parse.quote(identifier, safe="")
                       + "/" + urllib.parse.quote(track["name"], safe="/"))
                print(f"[archive] {name}", flush=True)
                try:
                    status, size, sha = download_file(url, target, args.timeout,
                                                      args.force, False)
                except (urllib.error.URLError, TimeoutError, socket.timeout, OSError,
                        IOError) as exc:
                    print(f"  [fail] {exc}", flush=True)
                    continue

                if status == "ok":
                    downloaded += 1
                    got_any = True
                    budget["bytes"] += size
                    append_manifest(dest, {
                        "file": name,
                        "source": "archive.org",
                        "url": url,
                        "license": item_license or "see item page",
                        "bytes": size,
                        "sha256": sha,
                        "fetched_utc": datetime.now(timezone.utc).isoformat(timespec="seconds"),
                    })
                    print(f"  [ok] {human_bytes(size)}", flush=True)
                else:
                    print(f"  [{status}]", flush=True)

            if got_any:
                items_done += 1
            time.sleep(args.delay)

    return downloaded, False


def main(argv: Optional[Iterable[str]] = None) -> int:
    init_console()
    repo_root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(
        description="Fetch public-domain / restriction-free audio samples.")
    parser.add_argument("--dest", type=Path, default=repo_root / "music" / "samples",
                        help="output directory (default: music/samples)")
    parser.add_argument("--source", choices=("all", "samplelib", "fixtures", "archive"),
                        default="all")
    parser.add_argument("--formats", default="", help="comma list, e.g. flac,mp3")
    parser.add_argument("--archive-items", type=int, default=3,
                        help="max archive.org items (default: 3)")
    parser.add_argument("--tracks-per-item", type=int, default=2,
                        help="max tracks per archive.org item (default: 2)")
    parser.add_argument("--max-mb", type=float, default=20.0,
                        help="per-file cap in MB (default: 20)")
    parser.add_argument("--max-total-mb", type=float, default=150.0,
                        help="total cap in MB (default: 150)")
    parser.add_argument("--timeout", type=float, default=20.0, help="network timeout seconds")
    parser.add_argument("--delay", type=float, default=0.5,
                        help="pause between archive.org items")
    parser.add_argument("--force", action="store_true", help="re-download existing files")
    parser.add_argument("--dry-run", action="store_true", help="print the plan only")
    args = parser.parse_args(list(argv) if argv is not None else None)

    formats = parse_formats(args.formats)
    if formats is not None:
        unknown = formats - {ext.lstrip('.') for ext in AUDIO_EXTS}
        if unknown:
            parser.error(f"unknown format(s): {', '.join(sorted(unknown))}")

    dest = args.dest
    if not args.dry_run:
        dest.mkdir(parents=True, exist_ok=True)
        write_readme(dest)

    budget = {"bytes": 0, "limit": args.max_total_mb * 1024 * 1024}
    samplelib_downloaded = 0
    fixtures_downloaded = 0
    archive_downloaded = 0
    archive_unreachable = False

    print(f"destination: {dest}", flush=True)
    if args.source in ("all", "samplelib"):
        samplelib_downloaded = fetch_samplelib(dest, args, formats, budget)
    if args.source in ("all", "fixtures"):
        fixtures_downloaded = fetch_fixtures(dest, args, formats, budget)
    if args.source in ("all", "archive"):
        archive_downloaded, archive_unreachable = fetch_archive(
            dest, args, formats, budget)

    total = samplelib_downloaded + fixtures_downloaded + archive_downloaded
    print()
    print(f"done: {total} downloaded "
          f"(samplelib={samplelib_downloaded}, fixtures={fixtures_downloaded}, "
          f"archive={archive_downloaded}), {human_bytes(budget['bytes'])}", flush=True)
    if not args.dry_run:
        print(f"manifest: {dest / 'manifest.jsonl'}", flush=True)

    if args.source in ("samplelib", "fixtures"):
        return 0
    if archive_unreachable and total == 0:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
