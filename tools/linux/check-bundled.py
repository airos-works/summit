#!/usr/bin/env python3
"""Reads out of a finished package which GStreamer, OpenH264, libde265, PipeWire plugin and libjxl it carries (#1168).

  check-bundled.py FOLDER/opt/summit/lib [MEDIA/share/licenses/versions.txt]

Stops when a library is not the version the build scripts name: one of the
distribution's would otherwise come back unseen. The AppImage passes
build-media.sh's list; the .deb and .rpm use the system's GStreamer.
"""
import glob, os, re, sys

lib = sys.argv[1]
script = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'build-deps.sh')).read()
wrong, found = [], []


def carried(pattern):
    return sorted(path for path in glob.glob(os.path.join(lib, pattern)) if not os.path.islink(path))


def data(path):
    with open(path, 'rb') as file:
        return file.read()


want = re.search(r'^LIBJXL_VERSION=(\S+)$', script, re.M).group(1)
soname = 'libjxl.so.' + '.'.join(want.split('.')[:2])
names = [os.path.basename(path) for path in carried('libjxl.so*')]
if names != [soname]:
    wrong.append(f'libjxl: {names}, not {soname}')
found.append('libjxl ' + want)

if len(sys.argv) > 2:
    versions = dict(line.split()[:2] for line in open(sys.argv[2]))
    gstreamer = versions['GStreamer'].encode()
    # PipeWire's plugin has PipeWire's version, summitaudio comes with Summit.
    ours = [path for path in carried('libgst*.so*') + carried('gstreamer-1.0/libgst*.so')
            if os.path.basename(path) not in ('libgstpipewire.so', 'libgstsummitaudio.so')]
    plugins = [path for path in ours if '/gstreamer-1.0/' in path]
    if len(plugins) < 40 or not carried('libgstreamer-1.0.so*'):
        wrong.append(f'only {len(plugins)} plugins of GStreamer in {lib}')
    wrong += [f'{os.path.basename(path)} is not of GStreamer {gstreamer.decode()}'
              for path in plugins if b'\0' + gstreamer + b'\0' not in data(path)]
    core = b''.join(data(path) for path in carried('libgstreamer-1.0.so*'))
    if b'GStreamer ' + gstreamer not in core:
        wrong.append(f'libgstreamer is not {gstreamer.decode()}')
    pipewire = os.path.join(lib, 'gstreamer-1.0/libgstpipewire.so')
    if not os.path.exists(pipewire) or b'\0' + versions['PipeWire'].encode() + b'\0' not in data(pipewire):
        wrong.append(f'the PipeWire plugin is not {versions["PipeWire"]}')
    # (The engine takes the cameras from this list of devices.)
    elif b'\0pipewiredeviceprovider\0' not in data(pipewire):
        wrong.append('the PipeWire plugin has no list of devices')
    # OpenH264 has no version text in it: it must be the file that was built.
    openh264 = carried('libopenh264.so*')
    built = os.path.join(os.path.dirname(sys.argv[2]), '../../lib/libopenh264.so.' + versions['OpenH264'])
    if len(openh264) != 1 or data(openh264[0]) != data(built):
        wrong.append(f'libopenh264 is not {versions["OpenH264"]}: {openh264}')
    # The shared object's soname follows the ABI, not the release number.
    de265 = carried('libde265.so*')
    built = os.path.join(os.path.dirname(sys.argv[2]), '../../lib/libde265.so')
    if len(de265) != 1 or data(de265[0]) != data(built) or not carried('gstreamer-1.0/libgstde265.so'):
        wrong.append(f'libde265 {versions["libde265"]} or its plugin is missing or different')
    found += [f'GStreamer {gstreamer.decode()} ({len(plugins)} plugins)', 'OpenH264 ' + versions['OpenH264'],
              'libde265 ' + versions['libde265'], 'PipeWire plugin ' + versions['PipeWire']]

if wrong:
    sys.exit('The package carries other libraries than were built:\n  ' + '\n  '.join(wrong))
print('carried: ' + ', '.join(found))
