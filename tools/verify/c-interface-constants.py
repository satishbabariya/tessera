#!/usr/bin/env python3
"""Prints the value of every constant and the layout of every struct of the C interface.

They are compiled into programs that use it, so they can never change in a major version.
The C compiler computes them, from the installed headers.

Usage: tools/verify/c-interface-constants.py <include directory>
"""
import os
import re
import subprocess
import sys
import tempfile

include = sys.argv[1]
compiler = os.environ.get("CC", "cc")
source = '#include <tessera/tessera.h>\n'


def run(*command, **options):
    return subprocess.run(command, check=True, capture_output=True, text=True, **options).stdout


code = run(compiler, "-E", "-P", "-I" + include, "-x", "c", "-", input=source)
names = []
for body in re.findall(r"\benum\b[^{;]*\{([^}]*)\}", code):
    for item in body.split(","):
        name = re.match(r"\s*(TESSERA_\w+)", item)
        if name:
            names.append(name.group(1))
macros = run(compiler, "-E", "-dM", "-I" + include, "-x", "c", "-", input=source)
names += re.findall(r"^#define (TESSERA_\w+) \(?-?(?:0x)?\d\w*\)?$", macros, re.MULTILINE)
structs = sorted(set(re.findall(r"\}\s*(tessera_\w+_t)\s*;", code)))


def members(struct):
    # The body of "typedef struct tessera_x {...} tessera_x_t;", which can have others in it
    end = re.search(r"\}\s*" + struct + r"\s*;", code).start()
    start, depth = end, 1
    while depth:
        start -= 1
        depth += {"}": 1, "{": -1}.get(code[start], 0)
    body = code[start + 1:end]
    while "{" in body:
        body = re.sub(r"\{[^{}]*\}", " ", body)
    for declaration in body.split(";"):
        name = re.search(r"\(\s*\*\s*(\w+)\s*\)", declaration) or re.search(r"(\w+)\s*(?:\[[^]]*\]\s*)*$", declaration)
        if name:
            yield name.group(1)


if len(names) < 100 or len(structs) < 5:
    sys.exit(f"Found only {len(names)} constants and {len(structs)} structs in {include}")

program = source + "#include <stddef.h>\n#include <stdio.h>\nint main(void) {\n"
for name in names:
    program += f'    printf("{name} = %lld\\n", (long long){name});\n'
for struct in structs:
    program += f'    printf("sizeof({struct}) = %zu\\n", sizeof({struct}));\n'
    for member in members(struct):
        program += f'    printf("offsetof({struct}, {member}) = %zu\\n", offsetof({struct}, {member}));\n'
program += "    return 0;\n}\n"
with tempfile.TemporaryDirectory() as directory:
    path = os.path.join(directory, "constants")
    run(compiler, "-I" + include, "-x", "c", "-", "-o", path, input=program)
    print("\n".join(sorted(run(path).splitlines())))
