# WindClone Python test: slicing, methods and split/join.
s = "python"
print("PYTEST str:", s.upper(), s[1:4], s[3:], s.replace("py", "mpy"), s.find("th"))
parts = "a,b,c".split(",")
print("PYTEST split:", parts, "-".join(parts))
