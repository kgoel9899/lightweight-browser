#!/usr/bin/env python3
"""Makes the clip on the front page from what tests/suites/real-demo.mjs recorded.
    python3 tools/clip.py demo.mp4 demo.json docs/images/feather.gif        needs ffmpeg and Pillow"""
import json, subprocess, sys, tempfile
from PIL import Image, ImageDraw, ImageFont

SAY = {
    'address': 'Type a word, and pages you know come up',
    'tabs': 'Ctrl+T, and addresses complete themselves',
    'drag': 'Drag tabs into order',
    'reopen': 'Closed one by mistake? Ctrl+Shift+T',
    'find': 'Ctrl+F finds text in the page',
    'import': 'One click brings bookmarks, settings and open tabs from Chrome',
    'memory': 'Tabs in the background go to sleep and give their memory back',
}
W, BAR, FPS = 960, 48, 8
FONT = '/usr/share/fonts/opentype/inter/Inter-SemiBold.otf'

video, cues, out = sys.argv[1:4]
steps = json.load(open(cues))
size = subprocess.check_output(['ffprobe', '-v', 'error', '-select_streams', 'v', '-show_entries', 'stream=width,height', '-of', 'csv=p=0', video], text=True)
w, h = map(int, size.strip().split(','))
H = round(h * W / w / 2) * 2
with tempfile.TemporaryDirectory() as tmp:
    inputs, chain, last = [], f'[0:v]fps={FPS},scale={W}:{H}:flags=lanczos,pad={W}:{H + BAR}:0:0:0x0b7a6c[v0]', 'v0'
    for i, (start, name) in enumerate(s for s in steps if s[1] in SAY):
        end = next(t for t, _ in steps if t > start)
        bar = Image.new('RGB', (W, BAR), (11, 122, 108))
        ImageDraw.Draw(bar).text((W / 2, BAR / 2), SAY[name], font=ImageFont.truetype(FONT, 21), fill='white', anchor='mm')
        bar.save(f'{tmp}/{i}.png')
        inputs += ['-i', f'{tmp}/{i}.png']
        chain += f";[{last}][{i + 1}:v]overlay=0:{H}:enable='between(t,{start},{end})'[v{i + 1}]"
        last = f'v{i + 1}'
    chain += f";[{last}]trim=start={max(0, steps[0][0] - .6)}:end={steps[-1][0]},setpts=PTS-STARTPTS,split[a][b];[a]palettegen=max_colors=200:stats_mode=diff[p];[b][p]paletteuse=dither=none:diff_mode=rectangle"
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', video, *inputs, '-filter_complex', chain, '-loop', '0', out], check=True)
