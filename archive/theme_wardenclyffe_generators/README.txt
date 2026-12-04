Wardenclyffe watch-face background generators (Python standard library only).
wtower2.png - the tower drawing and its caption - is the project author's own work (MIT, like the rest).
  tower_bg.py          the wtower2 blueprint -> main/face_bg565.c (RGB565), and with "lit" -> main/face_bg_lit565.c
                       (the lit lines of the scan band). It reads a 24-bit BMP: convert first, e.g.
                       sips -s format bmp wtower2.png --out wtower2.bmp
  preview_make_tower.py  despite its name, the PNG / GIF preview generator of an earlier "Telegraph" (Shannon
                       diagram) theme that was not kept; its output names are still Turkish
                       (shannon_arkaplan.png, shannon_animasyon.gif). Kept for reference only.
The generated .c files in main/ are what the firmware uses; these scripts are only needed to change the drawing.
