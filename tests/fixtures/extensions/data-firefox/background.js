self.events = [];
browser.alarms.onAlarm.addListener((alarm) => self.events.push({event: "onAlarm", name: alarm.name, at: Date.now()}));
browser.history.onTitleChanged.addListener((changed) => self.events.push({event: "onTitleChanged", changed}));
