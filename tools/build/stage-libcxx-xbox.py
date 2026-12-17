"""Stage the pinned libc++ headers with explicit Xenon/XDK configuration.

This is a header bring-up, not a completed standard-library runtime port.
"""
from pathlib import Path
import difflib
import hashlib
import json
import shutil

ROOT = Path(__file__).resolve().parents[2]
PIN = 'd9040c75cfea5928c804ab7c235fed06a63f743a'
source = ROOT / 'third_party/libcxx-upstream'
out = ROOT / 'third_party/libcxx-xbox'
stage = out / 'include'
shutil.copytree(source / 'include', stage, dirs_exist_ok=True)
shutil.copy2(source / 'LICENSE.TXT', out / 'LICENSE.TXT')
patch = []
hashes = {}


def edit(name, transform):
    before = (source / 'include' / name).read_text(encoding='utf-8')
    after = transform(before)
    if before == after:
        raise RuntimeError('No change for ' + name)
    (stage / name).write_text(after, encoding='utf-8')
    patch.extend(difflib.unified_diff(before.splitlines(True), after.splitlines(True),
        fromfile='a/include/' + name, tofile='b/include/' + name))
    hashes[name] = hashlib.sha256(after.encode()).hexdigest()


def config(s):
    old = '#if defined(_WIN32)\n#  define _LIBCPP_WIN32API'
    assert s.count(old) == 1
    return s.replace(old, '''#if defined(OPENSSL_XBOX360)
#  if !defined(__powerpc__) || __SIZEOF_POINTER__ != 4 || __BYTE_ORDER__ != __ORDER_BIG_ENDIAN__
#    error "Xenon libc++ configuration requires big-endian PPC32"
#  endif
#  define _LIBCPP_XBOX360
#  define _LIBCPP_BIG_ENDIAN
#  define _LIBCPP_MSVCRT_LIKE
#  define _LIBCPP_MSVCRT
#  define _LIBCPP_HAS_NO_LIBRARY_ALIGNED_ALLOCATION
#elif defined(_WIN32)
#  define _LIBCPP_WIN32API''')


edit('__config', config)
# XDK stdlib.h already supplies the abs/div overloads needed by cstdlib.
# Pulling libc++ math.h here also pulls C99 math unavailable in this CRT.
# This does not claim that the separate <cmath> interface is ported.
edit('stdlib.h', lambda s: s.replace(
    '#ifdef __cplusplus\n#include <math.h>',
    '#if defined(__cplusplus) && !defined(_LIBCPP_XBOX360)\n#include <math.h>'))
edit('stddef.h', lambda s: s.replace('#include_next <stddef.h>',
    '#include_next <stddef.h>\n#if defined(_LIBCPP_XBOX360) && defined(__cplusplus)\n'
    '// XDK SAL uses __null as an annotation macro, unlike Clang NULL.\n'
    '#undef NULL\n#define NULL 0\n#endif'))
# Declarations only: these C99 APIs must be implemented if reachable at link.
# Deliberately do not alias snprintf to the different _snprintf semantics.
for name in ('cstdlib', 'cstdio'):
    edit(name, lambda s, name=name: s.replace(
        '#include <' + ('stdlib.h' if name == 'cstdlib' else 'stdio.h') + '>',
        '#include <' + ('stdlib.h' if name == 'cstdlib' else 'stdio.h') + '>\n'
        '#if defined(_LIBCPP_XBOX360)\n#include "xbox360_c99.h"\n#endif'))
(out / 'xbox.patch').write_text(''.join(patch), encoding='utf-8')
(out / 'stage.json').write_text(json.dumps(dict(revision=PIN,
    status='header-bringup-not-runtime', hashes=hashes), indent=2) + '\n', encoding='utf-8')
print(stage)
