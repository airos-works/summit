#!/usr/bin/env python3
"""Where a page's main thread spends the time a benchmark measures (air/OS and Haiku, with page-sampler.c).

  timed-profile.py measures OUT.json
      when Speedometer has ended: its performance.measure() entries, over Summit's MCP server
      (MCP_URL, MCP_TOKEN; tools/interop2026/mcp.py)
  timed-profile.py report OUT.json PID.bin PID.img --symbols DIR [--suite RE] [--part sync|async|all|out]
      [--kinds | --suites | --inclusive | --callers RE] [--under RE] [-n N]
      DIR has libWebKit.so.1 and libJavaScriptCore.so.18 with their symbol tables, from the same build.
      --part out: everything outside the measured steps (loading the suites, mostly).

Speedometer's clock ticks every 1-2 ms, so a step's first and last samples can be its neighbour's.
"""
import argparse, array, bisect, collections, gzip, json, os, re, subprocess, sys
from pathlib import Path

MEASURES = ("JSON.stringify({origin: performance.timeOrigin, score: document.querySelector('#result-number')?.textContent,"
            " measures: performance.getEntriesByType('measure').map(m => [m.name, m.startTime, m.duration])})")

# The first kind that matches a frame, from the innermost frame outwards.
KINDS = [(kind, re.compile(pattern)) for kind, pattern in (
    ('GC: collection', r'JSC::Collector::|collectInMutatorThread|JSC::Heap::(collect|finalize|runEnd)'),
    ('GC: sweeping', r'::sweep\(|IncrementalSweeper|finishSweep'),
    ('GC: allocation', r'allocateSlowCase|LocalAllocator|didAllocate'),
    ('malloc and free', r'^(WTF::fast|mi_|_mi_|WTF::tryFast)'),
    ('JIT compiling', r'JSC::(DFG|FTL|JITWorklist|JITPlan|BaselineJIT)|operationOptimize|jitCompile|triggerTierUp'),
    ('inline caches', r'InlineCache|[rR]epatch|AccessCase|operation(Get|Put|In|Has|Instanceof).*(Optimize|GaveUp|Generic)'),
    ('parsing, bytecode', r'JSC::(Parser|BytecodeGenerator|Lexer|CodeBlock|UnlinkedFunction|ScriptExecutable|CodeCache|Bytecode)|prepareForExecution'),
    ('regular expressions', r'Yarr|RegExp'), ('JSON', r'LiteralParser|Stringifier'),
    ('strings', r'JSRopeString|resolveRope|AtomString|JSString'), ('content blocker', r'ContentExtensions'),
    ('accessibility', r'AXObject|Accessibility'), ('selector queries', r'SelectorQuery|SelectorDataList'),
    ('style', r'WebCore::Style::|Document::resolveStyle|updateStyleIfNeeded'),
    ('render tree', r'RenderTree(Updater|Builder)|tearDownRenderers'),
    ('layers', r'RenderLayerCompositor|updateLayerPositions|collectLayers|flushCompositing'),
    ('recording paint', r'paint|SkiaPainting|SkiaRecording'),
    ('layout', r'RenderBlock|RenderBox|Layout::|LayoutIntegration|FrameViewLayoutContext'),
    ('HTML parsing', r'HTMLFastPath|HTMLDocumentParser|FragmentForInner|tryFastParsing|HTMLTreeBuilder'),
    ('canvas', r'CanvasRendering|ImageBuffer|HTMLCanvas'), ('events', r'dispatchEvent|EventTarget|EventPath|EventDispatcher'),
    ('DOM and bindings', r'WebCore::(js|JS|setJS|Node|Element|Container|Document|HTML|SVG|Text|Styled|create|notifyNode|DOM)'),
    ('interpreter', r'llint|LLInt|Interpreter'), ('JavaScript runtime', r'JSC::|^operation'), ('JIT code', r'^\[JIT\]'),
    ('other WebKit', r'WebCore::|WebKit::|WTF::'))]


class Names:
    def __init__(self, images, symbols):
        self.images, self.symbols, self.tables, self.names = [], Path(symbols), {}, {}
        for line in open(images):
            fields = line.split(None, 2)
            if len(fields) == 3:
                self.images.append((int(fields[0], 16), int(fields[1], 16), os.path.basename(fields[2].strip())))
        self.images.sort()
        self.starts = [image[0] for image in self.images]

    def table(self, image):
        if image not in self.tables:
            path, entries = self.symbols / image, []
            if path.is_file():
                nm = subprocess.run(['nm', '-nC', '--defined-only', path], capture_output=True, text=True, check=True).stdout
                entries = [(int(f[0], 16), f[2]) for f in (l.split(' ', 2) for l in nm.splitlines()) if len(f) == 3 and f[1] in 'tTwWiV']
            self.tables[image] = ([e[0] for e in entries], [e[1] for e in entries])
        return self.tables[image]

    def name(self, address, is_caller):
        # A return address belongs to the instruction before it.
        address -= is_caller
        if address not in self.names:
            index, name = bisect.bisect_right(self.starts, address) - 1, '[JIT]'
            if index >= 0 and address < self.images[index][1]:
                start, _, image = self.images[index]
                addresses, names = self.table(image)
                at = bisect.bisect_right(addresses, address - start) - 1
                name = re.sub(r' \[clone.*|\.(cold|llvm|__uniq)[.\d]*', '', names[at]) if at >= 0 else f'<{image}>'
            elif address < 0:
                name = '[kernel]'
            self.names[address] = name
        return self.names[address]


def samples(path):
    data = array.array('q')
    data.frombytes((gzip.open if str(path).endswith('.gz') else open)(path, 'rb').read())
    at = 0
    while at + 2 <= len(data):
        depth, state = data[at + 1] & 0xffffffff, data[at + 1] >> 32
        if at + 2 + depth > len(data):
            break
        yield data[at], state, data[at + 2:at + 2 + depth]
        at += 2 + depth


def report(a):
    run = json.load(open(a.measures))
    steps = []
    for name, start, duration in run['measures']:
        match = re.fullmatch(r'(.+)-(sync|async)', name)
        if match and '.' in name:
            begin = (run['origin'] + start) * 1000
            steps.append((begin, begin + duration * 1000, match[1], match[2]))
    steps.sort()
    starts, names = [s[0] for s in steps], Names(a.images, a.symbols)
    patterns = {k: re.compile(getattr(a, k)) if getattr(a, k) else None for k in ('suite', 'under', 'callers')}
    counts, outside, suites = collections.Counter(), collections.Counter(), collections.Counter()
    total = measured = selected = 0
    for time, state, addresses in samples(a.samples):
        if state and not a.waiting or a.waiting and not state:
            continue
        total += 1
        at = bisect.bisect_right(starts, time) - 1
        step = steps[at] if at >= 0 and time <= steps[at][1] else None
        if step:
            measured += 1
            suites[step[2].split('.')[0], step[3]] += 1
        if a.kinds or not a.suites:
            frames = [names.name(address, i > 0) for i, address in enumerate(addresses)]
        if a.kinds:
            kind = next((k for f in frames for k, p in KINDS if f[0] != '<' and p.search(f)), 'other')
            (counts if step else outside)[kind] += 1
            continue
        if a.suites or (a.part == 'out') != (step is None):
            continue
        if step and (a.part in ('sync', 'async') and step[3] != a.part or patterns['suite'] and not patterns['suite'].search(step[2])):
            continue
        if patterns['under'] and not any(patterns['under'].search(f) for f in frames):
            continue
        selected += 1
        if a.callers:
            at = next((i for i, f in enumerate(frames) if patterns['callers'].search(f)), None)
            if at is not None:
                counts[' < '.join(f[:70] for f in frames[at + 1:at + 5])] += 1
        else:
            counts.update(set(frames) if a.inclusive else frames[:1])
    print(f"score {run.get('score')}: {total} samples, {measured} in measured steps ({100 * measured / max(total, 1):.0f} %)")
    if a.kinds:
        print(f"{'kind of work':22}{'measured':>9}{'rest':>9}")
        for kind, count in counts.most_common():
            print(f'{kind:22}{100 * count / max(sum(counts.values()), 1):8.1f}%{100 * outside[kind] / max(sum(outside.values()), 1):8.1f}%')
    elif a.suites:
        times = collections.Counter()
        for begin, end, step, part in steps:
            times[step.split('.')[0], part] += (end - begin) / 1000
        for suite in sorted({key[0] for key in times}):
            print(f"{suite[:44]:44}" + ''.join(f"  {part} {times[suite, part]:6.0f} ms ({suites[suite, part]} samples)" for part in ('sync', 'async')))
    else:
        print(f'{selected} selected')
        for name, count in counts.most_common(a.n):
            print(f'{100 * count / max(selected, 1):6.2f} {name[:200]}')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest='command', required=True)
    commands.add_parser('measures').add_argument('output')
    p = commands.add_parser('report')
    for name in ('measures', 'samples', 'images'):
        p.add_argument(name)
    p.add_argument('--symbols', required=True)
    p.add_argument('--part', choices=('sync', 'async', 'all', 'out'), default='all')
    for name in ('--suite', '--under', '--callers'):
        p.add_argument(name)
    for name in ('--kinds', '--suites', '--inclusive', '--waiting'):
        p.add_argument(name, action='store_true')
    p.add_argument('-n', type=int, default=60)
    a = parser.parse_args()
    if a.command == 'report':
        return report(a)
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'interop2026'))
    import mcp
    client = mcp.Client(os.environ['MCP_URL'], os.environ['MCP_TOKEN']).init()
    result = json.loads(mcp.text_of(client.call('evaluate', {'expression': MEASURES}, timeout=60)))
    if isinstance(result, dict) and 'measures' not in result:
        result = result['value']
    if isinstance(result, str):
        result = json.loads(result)
    json.dump(result, open(a.output, 'w'))
    print(f"score {result.get('score')}, {len(result['measures'])} measures")


if __name__ == '__main__':
    main()
