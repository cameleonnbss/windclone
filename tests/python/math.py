# WindClone Python test: base math module (0.1.869).
import math

print("PYTEST math:", round(math.sqrt(2), 3), round(math.pow(2, 10), 1), round(math.exp(1), 3), round(math.log(math.e), 3))
print("PYTEST math2:", round(math.sin(math.pi / 2), 3), round(math.cos(0), 3), round(math.atan2(1, 1), 3), round(math.degrees(math.pi), 1))
print("PYTEST math3:", math.floor(2.7), math.ceil(2.1), math.trunc(-2.7), math.factorial(5), math.isclose(0.1 + 0.2, 0.3, rel_tol=1e-9))
print("PYTEST math4:", math.frexp(8.0), round(math.modf(3.25)[0], 2), math.ldexp(1.5, 3))
