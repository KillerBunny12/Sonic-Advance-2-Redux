"""Makes the launcher's small compiler package (see README.md).

python3 make_toolchain.py <w64devkit-x64-2.12.0.7z.exe> <repo root> <SDL2 x86_64-w64-mingw32 folder> <out.7z>
Needs 7z and llvm-mingw's x86_64-w64-mingw32-clang on PATH (only to list the headers the game includes)."""
import os, re, shutil, subprocess, sys, tempfile

sfx, repo, sdl, out = sys.argv[1:5]
tmp = tempfile.mkdtemp()
subprocess.run(['7z', 'x', '-y', '-o' + tmp, sfx, '-xr!share', '-xr!lib32', '-xr!src'], check=True, stdout=subprocess.DEVNULL)
R = tmp + '/'
W = R + 'w64devkit/'
G = 'w64devkit/lib/gcc/x86_64-w64-mingw32/16.2.0/'

# 1. the Windows headers the game's sources include, then every header those could include
flags = ['-nostdinc', '-isystem', R + G + 'include', '-isystem', R + G + 'include-fixed', '-isystem', W + 'include',
         '-U__GNUC__', '-D__GNUC__=16', '-U__clang__', '-iquote', 'include', '-D', 'USA', '-D', 'GAME=GAME_SA2',
         '-D', 'PLATFORM_GBA=0', '-D', 'PLATFORM_SDL=1', '-D', 'PLATFORM_WIN32=0', '-I', sdl + '/include/SDL2',
         '-D_THREAD_SAFE', '-D', 'CPU_ARCH_X86=1', '-D', 'CPU_ARCH_ARM=0', '-D', 'DEBUG=0', '-D', 'PORTABLE=1',
         '-D', 'TAS_TESTING=0', '-D', 'ENABLE_DECOMP_CREDITS=1']
srcs = []
for d in ('src', 'libagbsyscall'):
    for root, _, fs in os.walk(os.path.join(repo, d)):
        srcs += [os.path.join(root, f) for f in fs if f.endswith(('.c', '.cc'))]
hdrs = set()
for s in srcs:
    lang = ['-x', 'c++', '-std=c++11', '-isystem', R + G + 'include/c++', '-isystem', R + G + 'include/c++/x86_64-w64-mingw32'] if s.endswith('.cc') else ['-x', 'c']
    r = subprocess.run(['x86_64-w64-mingw32-clang', '--target=x86_64-w64-mingw32'] + flags + lang + ['-M', s], cwd=repo,
                       capture_output=True, text=True)
    for t in r.stdout.replace('\\\n', ' ').split():
        if t.startswith(W + 'include/'):
            hdrs.add(os.path.normpath(t)[len(W + 'include/'):])
rx = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]', re.M)
todo = list(hdrs)
while todo:
    h = todo.pop()
    try:
        text = open(W + 'include/' + h, errors='ignore').read()
    except OSError:
        continue
    for inc in rx.findall(text):
        for c in (inc, os.path.normpath(os.path.join(os.path.dirname(h), inc))):
            if os.path.isfile(W + 'include/' + c) and c not in hdrs:
                hdrs.add(c)
                todo.append(c)
                break

# 2. everything else the build uses
keep = []
def add(p):
    if os.path.isfile(R + p):
        keep.append(os.path.normpath(p))
for f in ('COPYING.MinGW-w64-runtime.txt', 'README.md', 'VERSION.txt', 'w64devkit.ini'):
    add('w64devkit/' + f)
for f in os.listdir(W + 'etc'):
    add('w64devkit/etc/' + f)
big = set('busybox sh make gcc g++ cpp as ld ar ranlib nm objcopy strip'.split())
for f in os.listdir(W + 'bin'):  # the programs, and the small launchers busybox uses for each shell command
    if f[:-4] in big or os.path.getsize(W + 'bin/' + f) < 100 * 1024:
        add('w64devkit/bin/' + f)
for f in ('cc1.exe', 'cc1plus.exe', 'collect2.exe', 'lto-wrapper.exe'):
    add('w64devkit/libexec/gcc/x86_64-w64-mingw32/16.2.0/' + f)
for root, _, fs in os.walk(R + G):
    sub = os.path.relpath(root, R + G)
    if sub.split(os.sep)[0] in ('32', 'finclude', 'install-tools'):
        continue
    for f in fs:
        if sub == '.' and re.match(r'lib(gfortran|caf_|gomp|quadmath)', f):
            continue
        add(os.path.relpath(os.path.join(root, f), R))
for f in os.listdir(W + 'lib/bfd-plugins'):
    add('w64devkit/lib/bfd-plugins/' + f)
libs = set(('m mingw32 mingwex mingwthrd moldname msvcrt msvcrt-os ucrt ucrtbase pthread winpthread kernel32 user32 gdi32 '
            'comdlg32 winmm imm32 ole32 oleaut32 shell32 setupapi version uuid advapi32 cfgmgr32 ws2_32 ntdll mswsock').split())
for f in os.listdir(W + 'lib'):
    if f.endswith('.o') or (f.startswith('lib') and f.endswith('.a') and f[3:-2] in libs):
        add('w64devkit/lib/' + f)
for h in hdrs:
    add('w64devkit/include/' + h)
open(W + 'REDUX_TOOLCHAIN.txt', 'w').write('w64devkit 2.12.0, cut down for Sonic Advance 2 Redux (tools/toolchain_pack).\n')
keep.append('w64devkit/REDUX_TOOLCHAIN.txt')
lst = os.path.join(tmp, 'list.txt')
open(lst, 'w').write('\n'.join(sorted(set(keep))))
if os.path.exists(out):
    os.remove(out)
subprocess.run(['7z', 'a', '-t7z', '-mx=9', os.path.abspath(out), '@' + lst], cwd=tmp, check=True, stdout=subprocess.DEVNULL)
size = sum(os.path.getsize(R + p) for p in set(keep))
print('%d files, %.1f MB unpacked, %d headers -> %s (%.1f MB)' % (len(set(keep)), size / 2**20, len(hdrs), out, os.path.getsize(out) / 2**20))
shutil.rmtree(tmp)
