# Converte un video (mp4) in sprite sheet anim{k}.webp per la colonna artwork.
# Uso: python3 tools/make_anim.py video.mp4 ui/anim1.webp
import sys, subprocess, tempfile, glob, os
import numpy as np
from PIL import Image
COLS, ROWS, N, FW, FH = 10, 6, 60, 240, 572
src, dst = sys.argv[1], sys.argv[2]
d = tempfile.mkdtemp()
dur = float(subprocess.check_output(["ffprobe","-v","error","-show_entries","format=duration","-of","csv=p=0",src]).decode())
fps = N / dur
subprocess.check_call(["ffmpeg","-v","error","-i",src,"-vf",f"fps={fps:.6f}",f"{d}/f%03d.png"])
files = sorted(glob.glob(f"{d}/f*.png"))[:N]
while len(files) < N: files.append(files[-1])
y, x = np.mgrid[0:FH, 0:FW]
vig = 1 - 0.35*(((x-FW/2)/(FW/2))**2*0.6 + ((y-FH/2)/(FH/2))**2*0.4)
sheet = Image.new("RGB", (COLS*FW, ROWS*FH))
for i, f in enumerate(files):
    im = Image.open(f).convert("RGB"); W, H = im.size
    cw = round(H*480/1144); x0 = (W-cw)//2
    im = im.crop((x0, 0, x0+cw, H)).resize((FW, FH), Image.LANCZOS)
    a = np.asarray(im).astype(np.float32)
    a[1::3] *= 0.85
    a *= vig[..., None]
    sheet.paste(Image.fromarray(np.clip(a,0,255).astype(np.uint8)), ((i%COLS)*FW, (i//COLS)*FH))
sheet.save(dst, quality=72, method=6)
print(dst, os.path.getsize(dst)//1024, "KB")
