// WindClone — /lib/js/jsonfmt.js : formate un fichier JSON (Duktape, hors navigateur).
// Usage: /bin/js /lib/js/jsonfmt.js fichier.json
if (scriptArgs.length < 1) {
  print("usage: js jsonfmt.js <fichier.json>");
  exit(2);
}
var text = readFile(scriptArgs[0]);
var value = JSON.parse(text);
print(JSON.stringify(value, null, 2));
print("js jsonfmt: ok");
