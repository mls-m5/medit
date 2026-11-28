#!/usr/bin/env python3
"""Generates vim test cases for medit by running them through real vim.

Each case is a start text, a cursor position and keys in normal mode. Vim
runs the keys without a screen and reports the text, the cursor, the mode
and, in visual mode, the anchor. The cases are written to test/res/vimgen/
in the format of test/res/vim_*.md and are run by the VimGenerated test
suite.

The cases are deterministic: the same script and vim version give the same
files, so the names in known_differences.txt stay valid.

Usage: test/vim/generate_vim_tests.py [--vim vim]
"""

import argparse
import json
import os
import random
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT_DIR = os.path.join(ROOT, "test", "res", "vimgen")

# Settings that match what medit implements on purpose: backspace over
# everything, `o` copies the indentation, and indentation is four spaces.
VIM_SETTINGS = ("set nocompatible backspace=indent,eol,start autoindent "
                "shiftwidth=4 expandtab")

# No square brackets or lines starting with "---", "===", "##" or "```": the
# test format uses them.
TEXTS = [
    ["int main(int argc, char **argv) {",
     "    return foo(a, \"b c\", 'd');",
     "}"],
    ["hello there, you.",
     "",
     "  second line here",
     "last"],
    ["one two  three",
     "four-five six_seven",
     "    eight"],
]

ESC = "<esc>"

MOTIONS = [
    "h", "j", "k", "l", "w", "b", "e", "W", "B", "E", "0", "^", "$", "gg",
    "G", "fo", "to", "Fo", "To", "fe;", "fe,", "%", "}", "{", "2w", "3l",
    "2j", "ge", "+", "-",
]

EDITS = [
    "x", "X", "dd", "D", "C" + "X" + ESC, "s" + "X" + ESC, "J", "~", "rX",
    "dw", "de", "db", "d$", "d0", "dj", "dk", "dG", "dgg", "d2w", "2dw",
    "3x", "2dd", "cwX" + ESC, "ceX" + ESC, "cbX" + ESC, "c$X" + ESC,
    "ccX" + ESC, "diw", "daw", "ciwX" + ESC, "di(", "da(", "ci(X" + ESC,
    "di\"", "da\"", "ci\"X" + ESC, "dfo", "dto", "dFo", "dTo", "d%", "yyp",
    "yyP", "ywP", "ywp", "ddp", "ddP", "xp", "dwP", "yiwP", ">>", "<<",
    "xu", "ddu", "dwu", "ciwX" + ESC + "u", "x.", "dw.", "dd.",
]

INSERTS = [
    "iX" + ESC, "aX" + ESC, "AX" + ESC, "IX" + ESC, "oX" + ESC, "OX" + ESC,
    "iX", "aX", "AX", "oX", "iab\\bc" + ESC, "i\\b" + ESC, "a\\nX" + ESC,
    "iX" + ESC + "j.", "2iX" + ESC,
]

VISUAL = [
    "v", "vl", "vw", "ve", "v$", "vj", "vk", "vb", "viw", "vi(", "vi\"",
    "vwd", "ved", "vjd", "v$d", "vwcX" + ESC, "vey", "vey" + "P", "vw~",
    "vwU", "vwu", "vj>", "vwo", "vwoh", "vwx", "vwX", "V", "Vj", "Vd",
    "Vjd", "VjcX" + ESC, "vw" + ESC, "vwy" + "p",
]


def positions(text):
    """Cursor positions worth testing in `text`: starts, middles and ends of
    lines, empty lines and the start of indented text."""
    ret = []
    for y, line in enumerate(text):
        ret.append((y, 0))
        if line:
            ret.append((y, len(line) - 1))
            ret.append((y, len(line) // 2))
            indent = len(line) - len(line.lstrip())
            if indent:
                ret.append((y, indent))
    # Unique, in order.
    seen = set()
    return [p for p in ret if not (p in seen or seen.add(p))]


def make_cases():
    rng = random.Random(1234)
    groups = {"motion": [], "edit": [], "insert": [], "visual": [],
              "combination": []}

    def add(group, keys, text_index):
        text = TEXTS[text_index]
        for pos in sample(positions(text), 3):
            groups[group].append({"keys": keys, "text": text, "pos": pos})

    def sample(items, count):
        return items if len(items) <= count else rng.sample(items, count)

    for i in range(len(TEXTS)):
        for keys in MOTIONS:
            add("motion", keys, i)
        for keys in EDITS:
            add("edit", keys, i)
        for keys in INSERTS:
            add("insert", keys, i)
        for keys in VISUAL:
            add("visual", keys, i)

    # Pairs that can interact: a motion or edit followed by another, for
    # example the remembered column after `$`, counts past the end, or
    # undo and repeat after different edits.
    units = MOTIONS + EDITS + [k for k in INSERTS if k.endswith(ESC)]
    for _ in range(250):
        first, second = rng.choice(units), rng.choice(units)
        text_index = rng.randrange(len(TEXTS))
        pos = rng.choice(positions(TEXTS[text_index]))
        groups["combination"].append(
            {"keys": first + second, "text": TEXTS[text_index], "pos": pos})
    return groups


def vim_keys(keys):
    """The keys as vim gets them."""
    return (keys.replace(ESC, "\x1b").replace("\\b", "\x08")
            .replace("\\n", "\r"))


VIM_SCRIPT = r"""
let g:out = []
function! Record()
  call add(g:out, {'mode': mode(), 'line': line('.'), 'col': charcol('.'),
        \ 'vline': line('v'), 'vcol': charcol('v'),
        \ 'text': getline(1, '$')})
endfunction
for case in json_decode(join(readfile(g:input), "\n"))
  enew!
  call setline(1, case.text)
  call setcursorcharpos(case.pos[0] + 1, case.pos[1] + 1)
  call setreg('"', '')
  try
    call feedkeys(case.keys . "\<Cmd>call Record()\<CR>", 'xt')
  catch
    call add(g:out, {'error': v:exception})
  endtry
  call feedkeys("\<Esc>\<Esc>", 'xt')
endfor
call writefile([json_encode(g:out)], g:output)
qa!
"""


def run_vim(vim, cases):
    with tempfile.TemporaryDirectory() as directory:
        input_path = os.path.join(directory, "cases.json")
        output_path = os.path.join(directory, "results.json")
        script_path = os.path.join(directory, "run.vim")
        with open(input_path, "w") as f:
            json.dump([{"text": c["text"], "pos": c["pos"],
                        "keys": vim_keys(c["keys"])} for c in cases], f)
        with open(script_path, "w") as f:
            f.write(VIM_SETTINGS + "\nset hidden\n")
            f.write(f"let g:input = {json.dumps(input_path)}\n")
            f.write(f"let g:output = {json.dumps(output_path)}\n")
            f.write(VIM_SCRIPT)
        subprocess.run([vim, "-u", "NONE", "-i", "NONE", "-N", "-n", "-Es",
                        "-S", script_path],
                       check=False, timeout=300,
                       stdin=subprocess.DEVNULL)
        with open(output_path) as f:
            results = json.load(f)
    if len(results) != len(cases):
        sys.exit(f"vim returned {len(results)} results for {len(cases)} cases")
    return results


# Vim's modes as the test format writes them. In -Es mode vim reports normal
# mode as "c". Linewise visual is medit's "visual block".
MODES = {"n": "N", "c": "N", "i": "I", "v": "V", "V": "B"}


def mark(text, markers):
    """`text` (lines) with markers inserted at (line, column)."""
    lines = list(text)
    # From the end, so earlier positions stay valid.
    for (y, x), marker in sorted(markers, reverse=True):
        line = lines[y]
        lines[y] = line[:x] + marker + line[x:]
    return "\n".join(lines)


def escape_keys(keys):
    return keys  # Already in the test format: <esc>, \b and \n.


def write_case(f, name, case, result):
    mode = MODES.get(result["mode"])
    start = mark(case["text"],
                 [(tuple(case["pos"]), "[N-" + escape_keys(case["keys"]) + "]")])
    y, x = result["line"] - 1, result["col"] - 1
    markers = [((y, x), "[" + mode + "]")]
    if mode in ("V", "B"):
        markers.append(((result["vline"] - 1, result["vcol"] - 1), "[VA]"))
    end = mark(result["text"], markers)
    f.write(f"## {name}\n\n```\n{start}\n----\n{end}\n```\n\n")


def usable(case, result):
    if "error" in result or result.get("mode") not in MODES:
        return False
    keys = case["keys"]
    return "]" not in keys and "[" not in keys


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--vim", default="vim")
    args = parser.parse_args()

    version = subprocess.run([args.vim, "--version"], capture_output=True,
                             text=True).stdout.splitlines()[0]
    groups = make_cases()
    os.makedirs(OUT_DIR, exist_ok=True)
    total = 0
    for group, cases in groups.items():
        results = run_vim(args.vim, cases)
        path = os.path.join(OUT_DIR, f"vim_generated_{group}.md")
        with open(path, "w") as f:
            f.write(f"# Generated vim tests: {group}\n\n")
            f.write("Generated by test/vim/generate_vim_tests.py with "
                    f"{version}.\nDo not edit; regenerate instead.\n\n")
            for index, (case, result) in enumerate(zip(cases, results)):
                if not usable(case, result):
                    continue
                write_case(f, f"{group} {index}: {case['keys']}", case,
                           result)
                total += 1
    print(f"wrote {total} cases to {os.path.relpath(OUT_DIR, ROOT)}")


if __name__ == "__main__":
    main()
