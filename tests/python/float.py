# WindClone Python test: floating point (double precision, no math module).
a = 1.5 + 2.25
print("PYTEST float:", a, 10.0 / 4, 2.5 * 4, 7.5 - 0.5, 7.0 / 2)
print("PYTEST float2:", int(-7.9), 7 // 2, 2 ** 10, 5.5 % 2, 2.0 ** 3)
print("PYTEST float3:", round(3.14159, 2), round(2.5), round(3.5), abs(-4.25))
print("PYTEST float4:", 0.1 + 0.2 > 0.3, 1e3, 2.5e-1)
