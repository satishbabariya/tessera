#!/usr/bin/env python3
"""Prints the value of every constant and the size of every struct of the C interface.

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
structs = sorted(set(re.findall(r"\}\s*(tessera_\w+_t)\s*;", code)))
if len(names) < 100 or len(structs) < 5:
    sys.exit(f"Found only {len(names)} constants and {len(structs)} structs in {include}")

program = source + "#include <stdio.h>\nint main(void) {\n"
for name in names:
    program += f'    printf("{name} = %lld\\n", (long long){name});\n'
for struct in structs:
    program += f'    printf("sizeof({struct}) = %zu\\n", sizeof({struct}));\n'
program += "    return 0;\n}\n"
with tempfile.TemporaryDirectory() as directory:
    path = os.path.join(directory, "constants")
    run(compiler, "-I" + include, "-x", "c", "-", "-o", path, input=program)
    print("\n".join(sorted(run(path).splitlines())))
