CREATE TABLE autofill ( id INTEGER PRIMARY KEY, server TEXT NOT NULL, data TEXT, password TEXT, username TEXT, last_used INTEGER DEFAULT 0 NOT NULL );
CREATE TABLE autofill_encrypted ( id INTEGER PRIMARY KEY, server TEXT NOT NULL, data_encrypted TEXT, password_encrypted TEXT, username_encrypted TEXT, last_used INTEGER DEFAULT 0 NOT NULL );
CREATE TABLE history ( id INTEGER PRIMARY KEY, url TEXT NOT NULL, title TEXT, date INTEGER DEFAULT 0 NOT NULL, count INTEGER DEFAULT 0 NOT NULL );
INSERT INTO "history" VALUES(1,'http://shop.example:8099/set','shop.example /set ä',1797898750646,1);
INSERT INTO "history" VALUES(2,'http://news.example:8099/second?q=1','news.example /second?q=1 ä',1797898753044,1);
