# Read by dmgbuild; build_dmg.sh passes the app, the help picture and the background.
app, help_picture, background = defines["app"], defines["help"], defines["background"]
format = "UDZO"
files = [app, help_picture]
symlinks = {"Applications": "/Applications"}
icon_locations = {"CSP Mac Turbo.app": (170, 130), "Applications": (470, 130), "打不开看这里.png": (320, 310)}
window_rect = ((200, 200), (640, 540))
default_view = "icon-view"
icon_size = 112
text_size = 13
