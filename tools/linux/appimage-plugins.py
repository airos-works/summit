#!/usr/bin/env python3
"""Stops the AppImage's build when a GStreamer plugin is left out that the engine asks for (#1129).

  appimage-plugins.py APPDIR/opt/summit/lib PLUGINS GST_INSPECT

PLUGINS is the folder with all of Ubuntu's plugins. For each one that the
AppImage does not carry, GST_INSPECT names its elements; an element whose name
is a string in the engine, in GStreamer's libraries or in a carried plugin is
asked for by name somewhere. LEFT_OUT has those that are not needed.

An encoder or decoder that GStreamer chooses by format has its name nowhere:
start-test.sh records in the AppImage for that.
"""
import glob, os, re, subprocess, sys

LEFT_OUT = {
    # Named by the engine, not needed.
    'audiomixer': 'only with WEBKIT_GST_ENABLE_AUDIO_MIXER, and asked for before use',
    'inter': 'as audiomixer',
    'closedcaption': 'captions inside a video also need gst-plugins-rs, which Ubuntu does not have; asked for before use',
    'rawparse': 'a property is set where GStreamer uses it',
    'adaptivedemux2': 'the engine turns it off: it fetches outside the engine',
    'smoothstreaming': 'the engine turns it off (WEBKIT_GST_ENABLE_MSS_SUPPORT)',
    'svtav1': 'encodes AV1, as aom does',
    'x265': 'encodes HEVC; GPL',
    'goom': 'draws music, which the engine does not ask for',
    'multifile': 'of HLS and DASH sinks, which write files',
    'mpegtsmux': 'of HLS sinks, which write files',
    # The name is a word with another meaning there.
    'aes': '', 'alpha': '', 'bayer': '', 'compositor': '', 'gaudieffects': '', 'geometrictransform': '',
    'interlace': '', 'level': '', 'smooth': '', 'smpte': '', 'soundtouch': '', 'speed': '',
}

lib, plugins, inspect = sys.argv[1:]
name = lambda path: os.path.basename(path)[len('libgst'):-len('.so')]
carried = {name(path) for path in glob.glob(lib + '/gstreamer-1.0/libgst*.so')}
if not carried:
    sys.exit('no GStreamer plugins in ' + lib)

words = {}
for path in glob.glob(lib + '/libWPEWebKit*.so*') + glob.glob(lib + '/libgst*.so*') + glob.glob(lib + '/gstreamer-1.0/*.so'):
    if not os.path.islink(path):
        with open(path, 'rb') as file:
            for word in set(re.findall(rb'(?<=\0)[A-Za-z0-9_-]{3,40}(?=\0)', file.read())):
                words.setdefault(word.decode(), set()).add(os.path.basename(path))

wrong, silent, seen = [], [], 0
for path in sorted(glob.glob(plugins + '/libgst*.so')):
    plugin = name(path)
    if plugin in carried:
        continue
    told = subprocess.run([inspect, path], capture_output=True, text=True, errors='replace').stdout
    elements = re.findall(r'^  ([A-Za-z0-9_-]+): ', told, re.M)
    seen += len(elements)
    if 'Plugin Details' not in told:
        silent.append(plugin)
    if plugin not in LEFT_OUT:
        wrong += [f'{plugin}: {element} is named in {", ".join(sorted(words[element]))}' for element in elements if element in words]
if seen < 100:
    sys.exit(f'{inspect} named only {seen} elements of the plugins left out: this check sees nothing')
if wrong:
    sys.exit("The AppImage leaves out GStreamer plugins that something in it asks for:\n  " + '\n  '.join(wrong)
        + '\nAdd them to GST_PLUGINS (appimage.sh), or to LEFT_OUT here with the reason.')
print(f'GStreamer: {len(carried)} plugins carried, none missing among {seen} elements left out'
    + (f' (not readable: {", ".join(silent)})' if silent else ''))
