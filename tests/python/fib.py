# WindClone Python test: functions, lists and multiple assignment.
def fib(n):
    a, b = 0, 1
    out = []
    for _ in range(n):
        out.append(a)
        a, b = b, a + b
    return out

nums = fib(10)
print("PYTEST fib:", " ".join([str(x) for x in nums]))
total = 0
for x in nums:
    total += x
print("PYTEST fib sum:", total)
