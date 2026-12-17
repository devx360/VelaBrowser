"""Prepare a separate libc++ 20 header profile for WPE; not a complete runtime.

The LLVM release is independent of the libc++ 10 BoringSSL profile.
"""
from pathlib import Path
import difflib
import hashlib
import json
import re
import shutil
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
URL = 'https://github.com/llvm/llvm-project/releases/download/llvmorg-20.1.5/libcxx-20.1.5.src.tar.xz'
SHA = '39ceddb7ee02103809e59b8a87904fc40a8e4f33ff5cce95e6da1fc22406349f'
source = ROOT / 'third_party/libcxx20-upstream'
if not source.exists():
    archive = ROOT / 'out/downloads/libcxx-20.1.5.src.tar.xz'
    archive.parent.mkdir(parents=True, exist_ok=True)
    if not archive.exists():
        with urllib.request.urlopen(URL, timeout=60) as response:
            archive.write_bytes(response.read())
    if hashlib.sha256(archive.read_bytes()).hexdigest() != SHA:
        raise RuntimeError('LLVM archive hash mismatch')
    source.mkdir()
    with tarfile.open(archive) as tf:
        for member in tf.getmembers():
            parts = Path(member.name).parts
            if len(parts) < 2:
                continue
            member.name = str(Path(*parts[1:]))
            tf.extract(member, source, filter='data')
    (source / 'FETCH.json').write_text(json.dumps(dict(version='20.1.5', url=URL, sha256=SHA), indent=2)+'\n')
if json.loads((source / 'FETCH.json').read_text())['sha256'] != SHA:
    raise RuntimeError('Unexpected libc++ source provenance')
dest = ROOT / 'third_party/libcxx20-xbox'
include = dest / 'include'
shutil.copytree(source / 'include', include, dirs_exist_ok=True)
shutil.copy2(source / 'LICENSE.TXT', dest / 'LICENSE.TXT')
patch = []


def edit(name, before, after):
    text = (source / 'include' / name).read_text(encoding='utf-8')
    if text.count(before) != 1:
        raise RuntimeError('Unexpected upstream context: ' + name)
    changed = text.replace(before, after)
    (include / name).write_text(changed, encoding='utf-8')
    patch.extend(difflib.unified_diff(text.splitlines(True), changed.splitlines(True),
                                    fromfile='a/include/'+name, tofile='b/include/'+name))


edit('__config', '#  if defined(_WIN32)\n#    define _LIBCPP_WIN32API', '''#  if defined(XC_WPE_RUNTIME)
#    define _LIBCPP_SHORT_WCHAR 1
#    define _LIBCPP_MSVCRT_LIKE
#    define _LIBCPP_MSVCRT
#    define _LIBCPP_HAS_OPEN_WITH_WCHAR 0
#    define _LIBCPP_HAS_BITSCAN64 0
#  elif defined(_WIN32)
#    define _LIBCPP_WIN32API''')
edit('stddef.h', '#  include_next <stddef.h>', '''#  include_next <stddef.h>
#  if defined(XC_WPE_RUNTIME) && defined(__cplusplus)
// XDK SAL defines __null as an annotation; Clang's NULL must not expand to it.
#    undef NULL
#    define NULL 0
#  endif''')
# XDK supplies these C++ overloads already. Do not redefine them in the wrapper.
edit('stdlib.h', '[[__nodiscard__]] inline _LIBCPP_HIDE_FROM_ABI float abs',
     '#if !defined(XC_WPE_RUNTIME)\n[[__nodiscard__]] inline _LIBCPP_HIDE_FROM_ABI float abs')
text = (include / 'stdlib.h').read_text()
text = text.replace('// div\n', '#endif // !XC_WPE_RUNTIME\n\n// div\n', 1)
(include / 'stdlib.h').write_text(text)

# The Xbox 360 XDK math.h predates C99 but, unlike the modern MSVC CRT that
# libc++ 20 targets, it injects classic C90 float/long-double overloads into
# the global C++ namespace (acos/asin/.../tanh).  libc++'s math.h also exports
# its std::__math overloads globally; importing both sets is ill-formed in
# Clang.  Keep the XDK overloads for the classic surface, while continuing to
# export libc++'s C99 classification and modern math functions.
math_text = (source / 'include/math.h').read_text(encoding='utf-8')
classification_guard = '''#      ifndef _LIBCPP_MSVCRT
using std::__math::isfinite;'''
classification_xbox = '''#      if !defined(_LIBCPP_MSVCRT) || defined(XC_WPE_RUNTIME)
using std::__math::isfinite;'''
if math_text.count(classification_guard) != 1:
    raise RuntimeError('Unexpected upstream math.h classification context')
math_text = math_text.replace(classification_guard, classification_xbox, 1)
math_text = math_text.replace('#      endif // _LIBCPP_MSVCRT',
                              '#      endif // !_LIBCPP_MSVCRT || XC_WPE_RUNTIME', 1)
for function in (
    'acos', 'asin', 'atan', 'atan2', 'ceil', 'cos', 'cosh', 'exp', 'fabs',
    'floor', 'fmod', 'frexp', 'ldexp', 'log', 'log10', 'modf', 'pow', 'sin',
    'sinh', 'sqrt', 'tan', 'tanh',
):
    declaration = f'using std::__math::{function};'
    if math_text.count(declaration) != 1:
        raise RuntimeError('Unexpected upstream math.h overload context: ' + function)
    math_text = math_text.replace(
        declaration,
        '#      if !defined(XC_WPE_RUNTIME)\n' + declaration + '\n#      endif',
        1,
    )

# Suppressing the full `using std::__math::<classic>` declarations above is
# necessary because the legacy XDK already injects float/long-double C++
# overloads into the global namespace.  However, those using declarations also
# carry libc++'s integral and mixed-arithmetic promotion templates.  Without
# them calls such as fmod(double, float), sqrt(int), or pow(int, double) become
# ambiguous between the XDK overloads.  Restore only the promotion templates;
# exact floating-point calls still prefer the XDK non-template overloads.
xbox_promotions = r'''
#      if defined(XC_WPE_RUNTIME)

#        define _XC_WPE_UNARY_MATH_PROMOTION(_Name) \
  template <class _A1, std::__enable_if_t<std::is_integral<_A1>::value, int> = 0> \
  inline _LIBCPP_HIDE_FROM_ABI double _Name(_A1 __x) _NOEXCEPT { return std::__math::_Name(__x); }

_XC_WPE_UNARY_MATH_PROMOTION(acos)
_XC_WPE_UNARY_MATH_PROMOTION(asin)
_XC_WPE_UNARY_MATH_PROMOTION(atan)
_XC_WPE_UNARY_MATH_PROMOTION(ceil)
_XC_WPE_UNARY_MATH_PROMOTION(cos)
_XC_WPE_UNARY_MATH_PROMOTION(cosh)
_XC_WPE_UNARY_MATH_PROMOTION(exp)
_XC_WPE_UNARY_MATH_PROMOTION(fabs)
_XC_WPE_UNARY_MATH_PROMOTION(floor)
_XC_WPE_UNARY_MATH_PROMOTION(log)
_XC_WPE_UNARY_MATH_PROMOTION(log10)
_XC_WPE_UNARY_MATH_PROMOTION(sin)
_XC_WPE_UNARY_MATH_PROMOTION(sinh)
_XC_WPE_UNARY_MATH_PROMOTION(sqrt)
_XC_WPE_UNARY_MATH_PROMOTION(tan)
_XC_WPE_UNARY_MATH_PROMOTION(tanh)

#        undef _XC_WPE_UNARY_MATH_PROMOTION

template <class _A1, class _A2,
          std::__enable_if_t<std::is_arithmetic<_A1>::value && std::is_arithmetic<_A2>::value, int> = 0>
inline _LIBCPP_HIDE_FROM_ABI typename std::__promote<_A1, _A2>::type
atan2(_A1 __y, _A2 __x) _NOEXCEPT
{
    return std::__math::atan2(__y, __x);
}

template <class _A1, class _A2,
          std::__enable_if_t<std::is_arithmetic<_A1>::value && std::is_arithmetic<_A2>::value, int> = 0>
inline _LIBCPP_HIDE_FROM_ABI typename std::__promote<_A1, _A2>::type
fmod(_A1 __x, _A2 __y) _NOEXCEPT
{
    return std::__math::fmod(__x, __y);
}

template <class _A1, class _A2,
          std::__enable_if_t<std::is_arithmetic<_A1>::value && std::is_arithmetic<_A2>::value, int> = 0>
inline _LIBCPP_HIDE_FROM_ABI typename std::__promote<_A1, _A2>::type
pow(_A1 __x, _A2 __y) _NOEXCEPT
{
    return std::__math::pow(__x, __y);
}

template <class _A1, std::__enable_if_t<std::is_integral<_A1>::value, int> = 0>
inline _LIBCPP_HIDE_FROM_ABI double frexp(_A1 __x, int* __e) _NOEXCEPT
{
    return std::__math::frexp(__x, __e);
}

template <class _A1, std::__enable_if_t<std::is_integral<_A1>::value, int> = 0>
inline _LIBCPP_HIDE_FROM_ABI double ldexp(_A1 __x, int __e) _NOEXCEPT
{
    return std::__math::ldexp(__x, __e);
}

#      endif // XC_WPE_RUNTIME
'''
end_marker = '\n} // extern "C++"\n'
if math_text.count(end_marker) != 1:
    raise RuntimeError('Unexpected upstream math.h extern C++ context')
math_text = math_text.replace(end_marker, xbox_promotions + end_marker, 1)
(include / 'math.h').write_text(math_text, encoding='utf-8')
# Regenerate the patch from final files below, including multiple edits to one file.
config = (source / 'include/__config_site.in').read_text()
values = {
    '_LIBCPP_ABI_VERSION': '1', '_LIBCPP_ABI_NAMESPACE': '__xbox20',
    '_LIBCPP_HAS_THREADS': '1', '_LIBCPP_HAS_THREAD_API_EXTERNAL': '1',
    '_LIBCPP_HAS_MONOTONIC_CLOCK': '1', '_LIBCPP_HAS_UNICODE': '1',
    '_LIBCPP_HAS_WIDE_CHARACTERS': '1', '_LIBCPP_NO_VCRUNTIME': '',
    '_LIBCPP_DISABLE_VISIBILITY_ANNOTATIONS': '', '_LIBCPP_HAS_NO_STD_MODULES': '',
    '_LIBCPP_PSTL_BACKEND_SERIAL': '',
    '_LIBCPP_HARDENING_MODE_DEFAULT': '_LIBCPP_HARDENING_MODE_DEBUG',
}
def replace(match):
    boolean, name = match.group(1), match.group(2)
    if boolean:
        return '#define ' + name + ' ' + values.get(name, '0')
    return '#define ' + name + ' ' + values[name] if name in values else '/* ' + name + ' not configured */'
config = re.sub(r'^#cmakedefine(01)?\s+(\w+).*$', replace, config, flags=re.M)
config = config.replace('@_LIBCPP_ABI_DEFINES@', '').replace('@_LIBCPP_EXTRA_SITE_DEFINES@', '')
if '@' in config or '#cmakedefine' in config:
    raise RuntimeError('Unresolved libc++ config')
(include / '__config_site').write_text(config, encoding='utf-8')
(include / '__assertion_handler').write_text(
    '#pragma once\n#define _LIBCPP_ASSERTION_HANDLER(message) __builtin_trap()\n', encoding='utf-8')
patch = []
for name in ('__config', 'stdlib.h', 'stddef.h', 'math.h'):
    before = (source / 'include' / name).read_text()
    after = (include / name).read_text()
    patch.extend(difflib.unified_diff(before.splitlines(True), after.splitlines(True),
                                    fromfile='a/include/'+name, tofile='b/include/'+name))
(dest / 'xbox.patch').write_text(''.join(patch), encoding='utf-8')
(dest / 'stage.json').write_text(json.dumps(dict(version='20.1.5', archiveSHA256=SHA,
    status='WPE header bring-up; no complete libc++ runtime', abiNamespace='__xbox20'), indent=2)+'\n')
print(include)
