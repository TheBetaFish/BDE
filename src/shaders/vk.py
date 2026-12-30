#!/usr/bin/env python3
# SPDX-License-Identifier: 0BSD
"""Makes src/vk.h: of the Vulkan headers that bryairBSD has, only what gpu.c uses.

    python3 vk.py .../bryairBSD/lib/libvulkan/vulkan/vulkan_core.h
"""
import re
import sys
from pathlib import Path

here = Path(__file__).parent.parent
text = Path(sys.argv[1]).read_text()
text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
used = set(re.findall(r"\bPFN_\w+|\b[Vv][Kk]\w+", (here / "gpu.c").read_text()))
# These are put together from parts there.
used |= {"PFN_vk" + n for n in re.findall(r"\bF\((\w+)\)",
                                          (here / "gpu.c").read_text())}
used |= {"PFN_vkGetImageDrmFormatModifierPropertiesEXT"}

things = {}		# a name, and the text that declares it
order = []
values = {}		# a value of an enum, and which one


def add(name, body):
    if name not in things:
        things[name] = body
        order.append(name)


def name_of(body):
    for find in (r"typedef (?:enum|struct|union) (\w+) \{", r"(?:struct|union) (\w+) \{",
                 r"typedef [^(]*\(VKAPI_PTR\s+\*(\w+)\)", r"#define (\w+)",
                 r"VK_DEFINE_(?:NON_DISPATCHABLE_)?HANDLE\((\w+)\)",
                 r"static const \w+ (\w+)"):
        m = re.match(find, body)
        if m:
            return m.group(1)
    m = re.match(r"typedef (struct|union) (\w+) \2;", body)
    if m:
        return "=" + m.group(2)		# there's more of it further down
    m = re.match(r"typedef [^;]*?(\w+);", body)
    return m and m.group(1)


body = ""
for line in text.replace('extern "C" {', "").split("\n"):
    body += line + "\n"
    if body.startswith("#"):
        whole = not line.endswith("\\")
    else:
        whole = body.count("{") == body.count("}") and (
            line.endswith(";") or line == "" or
            line.startswith("VK_DEFINE_"))
    if whole:
        body = body.strip("\n")
        name = name_of(body)
        if name:
            add(name, body)
            if body.startswith("typedef enum"):
                for v in re.findall(r"[{,]\s*(VK_\w+)", body):
                    values[v] = name
        body = ""

wanted = set()
todo = list(used)
while todo:
    n = todo.pop()
    n = values.get(n, n)
    for n in (n, "=" + n):
        if n in things and n not in wanted:
            wanted.add(n)
            body = things[n]
            if body.startswith("typedef enum"):
                body = ""
            todo += re.findall(r"\b(?:PFN_)?[Vv][Kk]\w+", body)

out = ["""/* SPDX-License-Identifier: 0BSD */
/* What gpu.c needs of Vulkan. Written by src/shaders/vk.py from bryairBSD's
 * own headers, which have all of it. */
#ifndef VK_H
#define VK_H

#include <stddef.h>
#include <stdint.h>

#define VKAPI_PTR
#define VK_NULL_HANDLE 0
#define VK_DEFINE_HANDLE(object) typedef struct object##_T *object;
#if defined(__LP64__)
#define VK_DEFINE_NON_DISPATCHABLE_HANDLE(object) \\
	typedef struct object##_T *object;
#else
#define VK_DEFINE_NON_DISPATCHABLE_HANDLE(object) typedef uint64_t object;
#endif
"""]
skip = {"VK_NULL_HANDLE", "VK_DEFINE_HANDLE",
        "VK_DEFINE_NON_DISPATCHABLE_HANDLE", "VKAPI_PTR"}
for n in order:
    if n not in wanted or n in skip:
        continue
    body = things[n]
    if body.startswith("typedef enum"):
        kept = [v for v in re.findall(r"[{,]\s*(VK_\w+\s*=[^,}]*)", body)
                if re.match(r"\w+", v).group() in used]
        most = re.sub(r"(?<!^)(?=[A-Z])", "_", n).upper() + "_MOST"
        body = "typedef enum %s {\n\t%s\n} %s;" % (n, ",\n\t".join(
            [v.strip() for v in kept] + [most + " = 0x7fffffff"]), n)
    out.append(body)
out.append("\n#endif\n")
(here / "vk.h").write_text("\n".join(out))
