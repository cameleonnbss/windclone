// WindClone — /lib/js/stats.js : compte lignes, mots et octets d'un fichier.
// Usage: /bin/js /lib/js/stats.js fichier
if (scriptArgs.length < 1) {
  print("usage: js stats.js <fichier>");
  exit(2);
}
var text = readFile(scriptArgs[0]);
var lines = text.length === 0 ? 0 : text.split("\n").length;
if (text.length > 0 && text.charAt(text.length - 1) === "\n") lines--;
var words = 0;
var parts = text.split(/\s+/);
for (var i = 0; i < parts.length; i++) if (parts[i].length > 0) words++;
print("js stats: lines=" + lines + " words=" + words + " bytes=" + text.length);
