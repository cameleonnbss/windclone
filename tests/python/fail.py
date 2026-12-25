# WindClone Python test: uncaught exception must exit nonzero.
print("PYTEST fail: before error")
raise ValueError("intentional")
print("PYTEST fail: unreachable")
