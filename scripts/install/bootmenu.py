"""bootmenu.py <version> < boot.cfg > new - put /netbsd.arc-<version> first in the
NetBSD boot menu. The old first entry moves to just before "Drop to boot prompt",
so the numbers of the other entries stay the same (tests/autoboot/arm.sh uses them)."""
import sys
v = sys.argv[1]
l = sys.stdin.read().splitlines()
m = [i for i, x in enumerate(l) if x.startswith("menu=")]
new = f"menu=NetBSD {v}, Intel Arc 4K:rndseed /var/db/entropy-file;boot netbsd.arc-{v}"
assert m and new not in l, "no menu, or the entry exists"
assert "boot netbsd.arc" in l[m[0]], "the first entry is not an Arc kernel"
end = next(i for i in m if ":prompt" in l[i])
old = l[m[0]]
l[m[0]] = new
l.insert(end, old)
assert sum(x.startswith("menu=") for x in l) <= 9, "menu full: remove an old entry first"
assert "default=1" in l
print("\n".join(l))
