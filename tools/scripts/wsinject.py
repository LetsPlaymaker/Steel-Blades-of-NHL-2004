"""Test only: puts a whitespace text node in front of the parts that a menu component (.htc) finds by
child position, in the profile's copy of the file (the player's case: script error in eahtml_button.htc).

  python tools/scripts/wsinject.py <profile> button-old|button-new|leftnav-old|leftnav|leftnav-verify|none

button-old  EA's original EAHTML_button.htc (from work/base) + the text node before the button's <span>
button-new  the profile's EAHTML_button.htc (with Steel Blades' sbFindParts) + the same text node
leftnav-old EA's original left_nav.htc (from work/base) + a text node at the start of its body and of every nav_item_N
leftnav     the profile's left_nav.htc (with Steel Blades' sbKid/sbSub) + the same text nodes
leftnav-verify  no text nodes: checks that sbKid/sbSub find the same elements as EA's positions (top.sbVerifyResult)
none        puts the profile's files back (from work/scratch/wsinject)

The line count of each file stays the same, so the line numbers in error reports match the file.
"""
import pathlib
import shutil
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
BUTTON = r"fe\COMMON\htc\button\EAHTML_button.htc"
LEFTNAV = r"fe\COMMON\htc\left_nav\left_nav.htc"
TEXTNODE = 'document.body.insertBefore(document.createTextNode(" "), document.body.firstChild);'


def game(profile, rel):
    return ROOT / "work" / "profiles" / profile / "game" / rel


def backup(profile, rel):
    return ROOT / "work" / "scratch" / "wsinject" / profile / rel


def save(profile, rel):
    b = backup(profile, rel)
    if not b.exists():
        b.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(game(profile, rel), b)
    return b.read_bytes().decode("latin-1")


def put(profile, rel, text, old, new):
    if text.count(old) != 1:
        sys.exit(f"{rel}: '{old.strip()}' found {text.count(old)} times")
    out = text.replace(old, new)
    assert out.count("\n") == text.count("\n")
    game(profile, rel).write_bytes(out.encode("latin-1"))


def main():
    profile, case = sys.argv[1], sys.argv[2]
    if case == "none":
        for rel in (BUTTON, LEFTNAV):
            b = backup(profile, rel)
            if b.exists():
                shutil.copy2(b, game(profile, rel))
                b.unlink()
        print("restored")
        return
    if case == "button-old":
        save(profile, BUTTON)
        text = (ROOT / "work" / "base" / BUTTON).read_bytes().decode("latin-1")
        put(profile, BUTTON, text, "  <script>\r\n  \toBtn", "  <script>" + TEXTNODE + "\r\n  \toBtn")
    elif case == "button-new":
        text = save(profile, BUTTON)
        put(profile, BUTTON, text, "  <script>\r\n  sbFindParts();", "  <script>" + TEXTNODE + "\r\n  sbFindParts();")
    elif case in ("leftnav-old", "leftnav"):
        text = save(profile, LEFTNAV)
        if case == "leftnav-old":
            text = (ROOT / "work" / "base" / LEFTNAV).read_bytes().decode("latin-1")
        put(profile, LEFTNAV, text, 'ONEVENT="init();"', 'ONEVENT="sbWs();init();"')
        text = game(profile, LEFTNAV).read_bytes().decode("latin-1")
        put(profile, LEFTNAV, text, "\t\t\tfunction Reset()\r\n",
            "\t\t\tfunction sbWs(){var b=document.body,k=b.childNodes;for(var i=k.length-1;i>=0;i--){var n=k[i];"
            "if(n.id&&/^nav_item_\\d+$/.test(n.id))n.insertBefore(document.createTextNode(' '),n.firstChild);}"
            "b.insertBefore(document.createTextNode(' '),b.firstChild);};function Reset()\r\n")
    elif case == "leftnav-verify":
        text = save(profile, LEFTNAV)
        put(profile, LEFTNAV, text, 'ONEVENT="init();"', 'ONEVENT="sbVerify();init();"')
        text = game(profile, LEFTNAV).read_bytes().decode("latin-1")
        put(profile, LEFTNAV, text, "\t\t\tfunction Reset()\r\n",
            "\t\t\tfunction sbVerify(){var bad=[],c=0,B=document.body;function q(a,b,w){c++;if(!a||a!==b)bad.push(w);};"
            "for(var n=0;n<10;n++){var it=docAll['nav_item_'+n];q(B.childNodes[2*n],it,'item'+n);var s=sbSub(it);q(it.nextSibling,s,'next'+n);"
            "for(var k=0;k<8;k+=2)q(it.childNodes[k],sbKid(it,k),'i'+n+'.'+k);q(s.childNodes[0],sbKid(s,0),'s'+n+'.0');"
            "for(var m=2;m<12;m++){var b=sbKid(s,m);q(s.childNodes[m],b,'s'+n+'.'+m);q(b.childNodes[0],sbKid(b,0),'b'+n+'.'+m+'.0');"
            "q(b.childNodes[2],sbKid(b,2),'b'+n+'.'+m+'.2');}}top.sbVerifyResult='sbVerify '+c+' checks, mismatches: '+bad.length+' '+bad.slice(0,8).join(' ');};"
            "function Reset()\r\n")
    else:
        sys.exit("unknown case " + case)
    print(case, "applied")


main()
