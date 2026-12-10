#!/usr/bin/env python3
"""Checks the manual in runtime/docs/: links, anchors and code snippets.

  python runtime/docs/check_manual.py

- Every relative link points at a file inside runtime/ (the manual ships with the runtime,
  without the rest of the Vecto repository), and every #anchor names a heading of the
  target Markdown file (GitHub's heading anchors).
- Every ```gdscript and ```c block is preceded by a line
  `<!-- snippet: <path relative to runtime/> -->` and appears, line for line, in that file.
  GDScript sources must belong to an example scene that runtime/godot/examples/run_examples.gd
  runs; C sources must be built by runtime/c_api/CMakeLists.txt (its sample or tests).

Exit code 0 when everything holds, 1 with a list of problems otherwise.
"""
import re
import sys
from pathlib import Path

DOCS = Path(__file__).resolve().parent
RUNTIME = DOCS.parent
RUNNER = RUNTIME / 'godot' / 'examples' / 'run_examples.gd'
C_LISTS = RUNTIME / 'c_api' / 'CMakeLists.txt'
CHECKED_LANGUAGES = ('gdscript', 'c')

LINK = re.compile(r'(?<!!)\[[^\]]*\]\(([^)\s]+)\)')
SNIPPET = re.compile(r'^<!-- snippet: (\S+) -->$')
FENCE = re.compile(r'^```(\S*)\s*$')


def anchor_of(heading):
    text = heading.strip().lower()
    text = re.sub(r'[^\w\- ]', '', text)
    return text.replace(' ', '-')


def anchors(path):
    found = set()
    inside_fence = False
    for line in path.read_text(encoding='utf-8').splitlines():
        if FENCE.match(line):
            inside_fence = not inside_fence
        elif not inside_fence and line.startswith('#'):
            found.add(anchor_of(line.lstrip('#')))
    return found


def dedent(lines):
    indents = [len(line) - len(line.lstrip()) for line in lines if line.strip()]
    cut = min(indents) if indents else 0
    return [line[cut:].rstrip() for line in lines]


def contains(source_lines, block):
    size = len(block)
    for start in range(len(source_lines) - size + 1):
        if dedent(source_lines[start:start + size]) == block:
            return True
    return False


def check_links(page, text, problems):
    for target in LINK.findall(text):
        if re.match(r'^[a-z]+:', target):
            continue
        path_part, _, anchor = target.partition('#')
        resolved = (page.parent / path_part).resolve() if path_part else page
        if RUNTIME not in resolved.parents and resolved != RUNTIME:
            problems.append(f'{page.name}: link {target} leaves runtime/')
            continue
        if not resolved.exists():
            problems.append(f'{page.name}: link {target} points at a missing file')
            continue
        if anchor:
            if resolved.suffix != '.md':
                problems.append(f'{page.name}: link {target} has an anchor into a non-Markdown file')
            elif anchor not in anchors(resolved):
                problems.append(f'{page.name}: link {target}: no heading with that anchor')


def check_snippets(page, lines, problems, sources):
    index = 0
    while index < len(lines):
        fence = FENCE.match(lines[index])
        if not fence:
            index += 1
            continue
        language = fence.group(1)
        end = index + 1
        while end < len(lines) and not FENCE.match(lines[end]):
            end += 1
        block = dedent(lines[index + 1:end])
        if language in CHECKED_LANGUAGES:
            marker = SNIPPET.match(lines[index - 1]) if index > 0 else None
            if not marker:
                problems.append(f'{page.name}:{index + 1}: {language} block without a snippet line')
            else:
                source = RUNTIME / marker.group(1)
                sources.add(marker.group(1))
                if not source.is_file():
                    problems.append(f'{page.name}:{index + 1}: snippet source {marker.group(1)} is missing')
                elif not contains(source.read_text(encoding='utf-8').splitlines(), block):
                    problems.append(f'{page.name}:{index + 1}: block is not in {marker.group(1)}')
        index = end + 1


def check_sources_run(sources, problems):
    runner = RUNNER.read_text(encoding='utf-8')
    c_lists = C_LISTS.read_text(encoding='utf-8')
    for source in sorted(sources):
        path = Path(source)
        if path.suffix == '.gd':
            scene = 'res://' + path.parent.relative_to('godot/examples').as_posix() + '/'
            if not source.startswith('godot/examples/') or scene not in runner:
                problems.append(f'snippet source {source} is not an example scene run_examples.gd runs')
        elif path.suffix in ('.c', '.h'):
            relative = path.relative_to('c_api').as_posix() if source.startswith('c_api/') else None
            if relative is None or (relative not in c_lists and not relative.startswith('include/')):
                problems.append(f'snippet source {source} is not built by c_api/CMakeLists.txt')


def main():
    problems = []
    sources = set()
    pages = sorted(DOCS.glob('*.md'))
    if not pages:
        problems.append('no Markdown pages in runtime/docs')
    for page in pages:
        text = page.read_text(encoding='utf-8')
        check_links(page, text, problems)
        check_snippets(page, text.splitlines(), problems, sources)
    check_sources_run(sources, problems)
    if problems:
        for problem in problems:
            print('FAILED: ' + problem)
        return 1
    print(f'Manual check passed: {len(pages)} pages, links and anchors resolve, '
          f'{len(sources)} snippet sources match.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
