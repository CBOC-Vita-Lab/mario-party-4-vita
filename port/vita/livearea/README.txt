Shipped LiveArea art of the Mario Party 4 Vita port: icon0.png 128x128, pic0.png 960x544, bg0.png 840x500, startup.png 280x158 (8-bit palette PNGs),
template.xml.  Our own original art, drawn by port/vita/src/ui/boot_art.inc and written by
    LIVEAREA=1 sh port/tools/titleart/build_ui_host_test.sh OUT
(which also rewrites GENERIC_ART.sha256); no game artwork.  On the console the game replaces them in ur0:appmeta/MP4V00001 with pictures made from the
player's own disc (boot_titleart.cpp; MP5_ART_SOURCE=generic in config.txt keeps these).  Rules: docs/LOOK.md.
