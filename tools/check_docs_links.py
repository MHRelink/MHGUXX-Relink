#!/usr/bin/env python3
"""Check internal relative links/anchors in project Markdown docs (README*, FAQ*, docs/**, ohos/docs/**).

GitHub-style heading anchors; skips external URLs, code blocks and paths under third_party/build/obj/.work/dist.
Usage: tools/check_docs_links.py [--all] [--quiet] [paths...]
"""
import re, sys, unicodedata
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SKIP_DIRS = {'third_party', 'build', 'obj', '.work', '.git', 'dist', 'node_modules', 'target', 'game_resources', 'research', 'ohos-xengine-guide'}  # ohos-xengine-guide: Huawei 官方文档原样转存，链接指向华为站点结构，不在本仓库
LINK = re.compile(r'!?\[[^\]]*\]\(([^)\s]+)(?:\s+"[^"]*")?\)')
HTML = re.compile(r'<a\s+[^>]*href="([^"]+)"', re.I)
HEADING = re.compile(r'^(#{1,6})\s+(.*?)\s*#*\s*$')
AID = re.compile(r'<a\s+[^>]*id="([^"]+)"', re.I)
INLINE_CODE = re.compile(r'`[^`]*`')
CODE_FENCE = re.compile(r'^(```|~~~)')

def slug(text):
    text = INLINE_CODE.sub('', text)
    text = re.sub(r'!\[[^\]]*\]\([^)]*\)', '', text)
    text = re.sub(r'\[([^\]]*)\]\([^)]*\)', r'\1', text)
    text = re.sub(r'<[^>]+>', '', text)
    text = text.strip().lower()
    out = []
    for ch in text:
        if ch in (' ', '\t'):
            out.append('-')
        elif ch == '-' or ch == '_' or ch.isalnum() or unicodedata.category(ch).startswith('M'):
            out.append(ch)
    return ''.join(out)

def anchors(path):
    text = path.read_text(encoding='utf-8')
    seen, result, in_fence = {}, set(), False
    for line in text.splitlines():
        if CODE_FENCE.match(line.strip()):
            in_fence = not in_fence
            continue
        if in_fence:
            continue
        m = HEADING.match(line)
        if m:
            base = slug(m.group(2))
            n = seen.get(base, 0); seen[base] = n + 1
            result.add(base if n == 0 else f'{base}-{n}')
        for a in AID.findall(line):
            result.add(a.lower())
    return result

def check(path, cache):
    text = path.read_text(encoding='utf-8')
    # Huawei 官方文档原样转存（front-matter 带 url: https://developer.huawei.com/...）：链接指向华为站点
    # 结构，本仓库不存在对应文件——转存件不参与链接校验（docs/ohos-accel 的 xeg*.md 与 ohos-xengine-guide）。
    if re.match(r'^(---\n)?url:\s*https://developer\.huawei\.com', text):
        return []
    errs, in_fence = [], False
    for lineno, line in enumerate(text.splitlines(), 1):
        if CODE_FENCE.match(line.strip()):
            in_fence = not in_fence
            continue
        if in_fence:
            continue
        for m in LINK.finditer(line):
            target = m.group(1)
            if re.match(r'^[a-zA-Z][a-zA-Z0-9+.-]*:', target) or target.startswith('//'):
                continue
            file_part, _, anchor = target.partition('#')
            tp = path if not file_part else (path.parent / file_part.split('?')[0]).resolve()
            if not tp.exists():
                errs.append(f'line {lineno}: missing file {target}'); continue
            if anchor:
                if tp not in cache: cache[tp] = anchors(tp)
                if anchor.lower() not in cache[tp] and anchor not in cache[tp]:
                    errs.append(f'line {lineno}: missing anchor {target}')
        for m in HTML.finditer(line):
            target = m.group(1)
            if target.startswith('#'):
                if len(target) > 1 and target[1:].lower() not in anchors(path):
                    errs.append(f'line {lineno}: missing html anchor {target}')
            elif not re.match(r'^[a-zA-Z][a-zA-Z0-9+.-]*:', target) and not target.startswith('//'):
                file_part, _, anchor = target.partition('#')
                tp = (path.parent / file_part).resolve()
                if not tp.exists(): errs.append(f'line {lineno}: missing html file {target}')
                elif anchor:
                    if tp not in cache: cache[tp] = anchors(tp)
                    if anchor.lower() not in cache[tp]: errs.append(f'line {lineno}: missing html anchor {target}')
    return errs

def discover(argv):
    if argv:
        return sorted(Path(a).resolve() for a in argv if Path(a).exists())
    files = set()
    for pat in ('README*.md', 'FAQ*.md'):
        files.update(ROOT.glob(pat))
    for d in ('docs', 'ohos/docs'):
        for p in (ROOT / d).rglob('*.md'):
            if not any(part in SKIP_DIRS for part in p.relative_to(ROOT).parts):
                files.add(p)
    return sorted(files)

def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    quiet = '--quiet' in sys.argv
    files = discover(args)
    cache, bad = {}, 0
    for p in files:
        errs = check(p, cache)
        bad += len(errs)
        if errs and not quiet:
            rel = p.relative_to(ROOT) if p.is_relative_to(ROOT) else p
            print(f'{rel}: {len(errs)} broken')
            for e in errs[:20]: print('  ', e)
            if len(errs) > 20: print(f'   ... {len(errs)-20} more')
    print(f'docs-links: {len(files)} files, {bad} broken')
    return 1 if bad else 0

if __name__ == '__main__':
    raise SystemExit(main())
