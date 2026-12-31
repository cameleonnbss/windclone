.mode box
DROP TABLE IF EXISTS windclone_items;
CREATE TABLE windclone_items(id INTEGER PRIMARY KEY, label TEXT);
INSERT INTO windclone_items(label) VALUES('sqlite-ok');
SELECT id, label FROM windclone_items;
