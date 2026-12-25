# WindClone Python test: imports of modules from disk, sys.path, sys.argv.
import sys
import wclib
from modtest import double, TAG

print("PYTEST import:", wclib.scale(4), double(21), TAG, wclib.VERSION,
      round(wclib.mean([1.0, 2.0, 3.0]), 1))
print("PYTEST argv:", len(sys.argv) >= 1,
      "/lib/python" in sys.path, "/tests/python" in sys.path)
