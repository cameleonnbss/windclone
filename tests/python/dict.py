# WindClone Python test: dict, sorted, comprehensions.
counts = {}
for ch in "windclone":
    counts[ch] = counts.get(ch, 0) + 1
keys = sorted(counts.keys())
print("PYTEST dict:", keys, counts["w"], counts["n"], len(counts))
squares = [i * i for i in range(6) if i % 2 == 1]
print("PYTEST comp:", squares)
