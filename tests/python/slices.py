# WindClone Python test: slices with step on str, bytes, tuple and list.
s = "windclone"
print("PYTEST slice str:", s[::2], s[::-1], s[1:7:2], s[-1::-2])
b = b"abcdef"
print("PYTEST slice bytes:", b[::2], b[::-1])
t = (0, 1, 2, 3, 4, 5)
print("PYTEST slice tuple:", t[::2], t[::-2], t[1:5:2])
l = list(range(10))
print("PYTEST slice list:", l[::3], l[::-3], l[8:2:-2])
