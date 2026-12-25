# WindClone utility: count lines, words and bytes in a file (wc style).
import sys

if len(sys.argv) < 2:
    print("usage: wordcount.py FILE")
else:
    f = open(sys.argv[1])
    data = f.read()
    f.close()
    lines = len(data.split("\n")) - 1
    words = len(data.split())
    print("PYTEST wc:", lines, words, len(data), sys.argv[1])
