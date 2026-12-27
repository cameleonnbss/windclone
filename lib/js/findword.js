// WindClone — /lib/js/findword.js : recherche une chaine dans un fichier.
// Usage: /bin/js /lib/js/findword.js motif fichier
if (scriptArgs.length < 2) {
  print("usage: js findword.js <motif> <fichier>");
  exit(2);
}
var needle = scriptArgs[0];
var lines = readFile(scriptArgs[1]).split("\n");
var hits = 0;
for (var i = 0; i < lines.length; i++) {
  if (lines[i].indexOf(needle) >= 0) {
    hits++;
    print((i + 1) + ": " + lines[i]);
  }
}
print("js findword: " + hits);
