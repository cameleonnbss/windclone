# WindClone Python test: loops, comparisons and list assignment.
data = [5, 3, 9, 1, 7, 2]
for i in range(len(data)):
    for j in range(i + 1, len(data)):
        if data[j] < data[i]:
            data[i], data[j] = data[j], data[i]
print("PYTEST sort:", data)
