#!/usr/bin/env python3
"""Tiny X11 driver for Xvfb :99 — screenshot, click, type, key, list windows."""
import sys, time, os
from Xlib import X, display, XK
from Xlib.ext import xtest
from PIL import Image

d = display.Display(os.environ.get("DISPLAY", ":99"))
root = d.screen().root

def shot(path):
    g = root.get_geometry()
    raw = root.get_image(0, 0, g.width, g.height, X.ZPixmap, 0xffffffff)
    img = Image.frombytes("RGB", (g.width, g.height), raw.data, "raw", "BGRX")
    img.save(path)
    print("saved", path, g.width, g.height)

def click(x, y, button=1):
    xtest.fake_input(d, X.MotionNotify, x=x, y=y); d.sync(); time.sleep(0.05)
    xtest.fake_input(d, X.ButtonPress, button); d.sync(); time.sleep(0.05)
    xtest.fake_input(d, X.ButtonRelease, button); d.sync()

def key(name, mods=()):
    codes = []
    for m in mods:
        codes.append(d.keysym_to_keycode(XK.string_to_keysym(m)))
    ks = XK.string_to_keysym(name)
    kc = d.keysym_to_keycode(ks)
    for c in codes: xtest.fake_input(d, X.KeyPress, c)
    xtest.fake_input(d, X.KeyPress, kc); d.sync(); time.sleep(float(os.environ.get("KEYHOLD","0.03")))
    xtest.fake_input(d, X.KeyRelease, kc)
    for c in reversed(codes): xtest.fake_input(d, X.KeyRelease, c)
    d.sync()

SHIFTED = '~!@#$%^&*()_+{}|:"<>?'
NAMES = {' ':'space','.':'period',':':'colon','/':'slash','-':'minus','_':'underscore','!':'exclam','@':'at','\n':'Return','\t':'Tab','0':'0','1':'1','2':'2','3':'3','4':'4','5':'5','6':'6','7':'7','8':'8','9':'9'}
def typestr(s):
    for ch in s:
        if ch in NAMES: name = NAMES[ch]
        else: name = ch
        mods = ("Shift_L",) if (ch.isupper() or ch in SHIFTED) else ()
        key(name, mods); time.sleep(0.02)

def toplevels():
    out=[]
    for c in root.query_tree().children:
        try:
            if c.get_attributes().map_state == X.IsViewable:
                out.append(c)
        except Exception: pass
    return out

def focus(name=None):
    cands = toplevels()
    if name:
        cands = [w for w in cands if (w.get_wm_name() or "") == name] or cands
    if not cands: print("no viewable toplevel"); return
    w = cands[-1]
    w.set_input_focus(X.RevertToParent, X.CurrentTime); d.sync()
    print("focused", hex(w.id), repr(w.get_wm_name()))

def wins():
    def walk(w, depth=0):
        try:
            attrs = w.get_attributes(); g = w.get_geometry()
            name = w.get_wm_name()
        except Exception: return
        if attrs.map_state == X.IsViewable and (name or depth<=1):
            print("  "*depth, hex(w.id), repr(name), g.x, g.y, g.width, g.height)
        for c in w.query_tree().children: walk(c, depth+1)
    walk(root)

if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "shot": shot(sys.argv[2])
    elif cmd == "click": click(int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4]) if len(sys.argv)>4 else 1)
    elif cmd == "type": focus(); typestr(sys.argv[2])
    elif cmd == "focus": focus(sys.argv[2] if len(sys.argv)>2 else None)
    elif cmd == "key": focus(); key(sys.argv[2], tuple(sys.argv[3:]))
    elif cmd == "wins": wins()
    elif cmd == "move": xtest.fake_input(d, X.MotionNotify, x=int(sys.argv[2]), y=int(sys.argv[3])); d.sync()
