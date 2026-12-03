#!/usr/bin/env python3
"""Audit an upstream tarball against the source tree we actually build from.

Why this exists
---------------
`doc/distribution-spec.md` 6.3 asks the src-deps-* archive to state "upstream
source, unmodified". That statement was never checked by anything, and it was
wrong: `ffbuild/library.mak` carries a MinGW build-system patch. Shipping the
pristine tarball without that patch breaks LGPLv3's "corresponding source"
requirement, and no automated judgement catches it (7.4 note, 2026-12-03).

This script does the check that was missing:

    tarball  +  changes.diff  ==  tree we build from

It classifies every file pair into identical / line-endings-only / generated /
real-difference, writes the real differences as a `patch -p1` compatible diff,
then re-applies that diff to a pristine extraction and asserts the result is
byte-identical to the build tree. Exit code 1 means the archive would be
incomplete or wrong.

Usage
-----
    python scripts/audit_src_deps.py \\
        --tarball ffmpeg-4.4.4.tar.xz \\
        --tree sdk/3rdparty/ffmpeg-4.4.4 \\
        --diff-out changes.diff

`--tarball` may be omitted when `--extracted` already points at an unpacked
copy. Requires the `patch` utility (Git Bash on Windows) for the round-trip
proof; without it the script still reports differences but marks the proof as
skipped.
"""

import argparse
import difflib
import io
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile

# Files the build generates inside the tree. They never exist upstream, and
# their absence from the tarball is expected rather than a source change.
GENERATED_NAMES = {
    'config.h', 'config.mak', '.version', 'doc/config.texi',
    'libavutil/avconfig.h', 'libavutil/ffversion.h',
}
GENERATED_SUFFIXES = ('.o', '.d', '.a', '.pc', '.ver', '.def', '.lib',
                      '.dll', '.so', '.exe', '.exp', '.pdb', '.manifest', '.res')
GENERATED_PREFIXES = ('ffbuild/', 'doc/examples/pc-uninstalled/')

# Files we add on purpose. Listed explicitly so a new one cannot slip in
# unnoticed -- that is the whole point of the audit.
EXPECTED_ADDED = {'build.sh', 'build_linux_arm.sh'}


def walk(root):
    out = {}
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if d != '.git']
        for name in filenames:
            full = os.path.join(dirpath, name)
            rel = os.path.relpath(full, root).replace(os.sep, '/')
            out[rel] = full
    return out


def read_normalized(path):
    """Read as bytes with CRLF folded to LF.

    The working copy is CRLF because of core.autocrlf; upstream is LF. Line
    endings do not change what the compiler sees, so they must not be reported
    as a source modification -- but they also must not be silently ignored when
    *content* differs, hence the two-stage comparison in main().
    """
    with open(path, 'rb') as handle:
        return handle.read().replace(b'\r\n', b'\n')


def is_generated(rel):
    if rel in GENERATED_NAMES:
        return True
    if rel.endswith(GENERATED_SUFFIXES):
        return True
    if any(rel.startswith(prefix) for prefix in GENERATED_PREFIXES):
        return True
    # configure emits <name>_list.c and lib<name>.version per component.
    if rel.endswith('_list.c') or rel.endswith('.version'):
        return True
    return False


def extract(tarball, dest):
    with tarfile.open(tarball, 'r:*') as archive:
        members = archive.getmembers()
        roots = {m.name.split('/')[0] for m in members if m.name}
        try:
            # Python 3.12+ wants an explicit policy; older versions reject it.
            archive.extractall(dest, filter='data')
        except TypeError:
            archive.extractall(dest)
    if len(roots) != 1:
        raise SystemExit('tarball has %d top-level entries, expected 1' % len(roots))
    return os.path.join(dest, roots.pop())


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--tarball', help='upstream release tarball (.tar.xz/.gz)')
    parser.add_argument('--extracted', help='already-unpacked upstream tree')
    parser.add_argument('--tree', required=True, help='tree we build from')
    parser.add_argument('--diff-out', help='write the real differences here')
    args = parser.parse_args()

    if not args.tarball and not args.extracted:
        parser.error('one of --tarball / --extracted is required')

    temp_root = None
    try:
        if args.extracted:
            upstream = args.extracted
        else:
            temp_root = tempfile.mkdtemp(prefix='sb_srcdeps_')
            upstream = extract(args.tarball, temp_root)

        up = walk(upstream)
        tree = walk(args.tree)

        missing = sorted(set(up) - set(tree))
        added = sorted(set(tree) - set(up))

        identical = []
        eol_only = []
        real_diff = []
        for rel in sorted(set(up) & set(tree)):
            left = open(up[rel], 'rb').read()
            right = open(tree[rel], 'rb').read()
            if left == right:
                identical.append(rel)
            elif left.replace(b'\r\n', b'\n') == right.replace(b'\r\n', b'\n'):
                eol_only.append(rel)
            else:
                real_diff.append(rel)

        unexpected_added = [f for f in added
                            if f not in EXPECTED_ADDED and not is_generated(f)]

        print('upstream files      : %d' % len(up))
        print('build-tree files    : %d' % len(tree))
        print('  identical         : %d' % len(identical))
        print('  line-endings only : %d' % len(eol_only))
        print('  real difference   : %d %s' % (len(real_diff), real_diff or ''))
        print('  added by us       : %d' % len(added))
        print('  missing vs upstrm : %d %s' % (len(missing), missing or ''))
        print('  unexplained added : %d %s' % (len(unexpected_added),
                                               unexpected_added or ''))

        failed = bool(missing) or bool(unexpected_added)

        if real_diff and args.diff_out:
            chunks = []
            for rel in real_diff:
                left = read_normalized(up[rel]).decode('utf-8').splitlines(keepends=True)
                right = read_normalized(tree[rel]).decode('utf-8').splitlines(keepends=True)
                chunks.extend(difflib.unified_diff(
                    left, right, fromfile='a/' + rel, tofile='b/' + rel, n=3))
            with io.open(args.diff_out, 'w', encoding='utf-8', newline='\n') as handle:
                handle.writelines(chunks)
            print('wrote %d patched file(s) to %s' % (len(real_diff), args.diff_out))

            # Round-trip proof: pristine extraction + diff == build tree.
            patcher = shutil.which('patch')
            if patcher:
                proof_root = tempfile.mkdtemp(prefix='sb_srcdeps_proof_')
                try:
                    proof = extract(args.tarball, proof_root) if args.tarball else None
                    if proof is None:
                        print('round-trip: SKIPPED (no --tarball to re-extract)')
                    else:
                        with open(args.diff_out, 'rb') as handle:
                            applied = subprocess.run(
                                [patcher, '-p1', '--forward', '--silent'],
                                cwd=proof, stdin=handle)
                        if applied.returncode != 0:
                            print('round-trip: FAILED (patch did not apply)')
                            failed = True
                        else:
                            bad = [rel for rel in real_diff
                                   if read_normalized(os.path.join(proof, rel))
                                   != read_normalized(os.path.join(args.tree, rel))]
                            if bad:
                                print('round-trip: FAILED (diff is incomplete: %s)' % bad)
                                failed = True
                            else:
                                print('round-trip: OK (pristine + diff == build tree)')
                finally:
                    shutil.rmtree(proof_root, ignore_errors=True)
            else:
                print('round-trip: SKIPPED (patch utility not found)')
        elif real_diff:
            print('real differences exist but --diff-out not given: archive would be incomplete')
            failed = True

        if not real_diff and args.diff_out:
            io.open(args.diff_out, 'w', encoding='ascii', newline='\n').close()
            print('no real differences; wrote empty %s' % args.diff_out)

        return 1 if failed else 0
    finally:
        if temp_root:
            shutil.rmtree(temp_root, ignore_errors=True)


if __name__ == '__main__':
    sys.exit(main())
