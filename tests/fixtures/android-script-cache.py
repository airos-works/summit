"""Generate a local cache stress page (#1272). Serve the output over HTTP.

With a debug build, sample 'adb shell run-as works.airos.summit du -sk
cache/JavaScript' during the load. On an 8 GB free volume 60 scripts should
cross the budget and trigger more than one drop without a restart. Use
--count 240 on a volume with over 32 GB free.
"""
import argparse
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--count', type=int, default=60)
    args = parser.parse_args()
    args.directory.mkdir(parents=True, exist_ok=True)
    for n in range(args.count):
        with (args.directory / f'code{n}.js').open('w') as script:
            script.write('(() => {\n')
            for i in range(12000):
                script.write(f'function f{i}(a) {{ return a * {n * 12000 + i} + Math.log(a) }}\n')
            script.write('window.result = f5000(5)\n})()\n')
    (args.directory / 'index.html').write_text(f"""<!doctype html>
<title>Compiled script cache</title>
<output></output>
<script type="module">
for (let i = 0; i < {args.count}; ++i) {{
    const script = document.createElement('script')
    script.src = 'code' + i + '.js'
    await new Promise((resolve, reject) => {{
        script.onload = resolve
        script.onerror = reject
        document.head.append(script)
    }})
    document.querySelector('output').value = (i + 1) + ' scripts, last result ' + window.result
    await new Promise(resolve => setTimeout(resolve, 350))
}}
</script>
""")


if __name__ == '__main__':
    main()
