'use strict';
// Opens the test page from the toolbar button; the checks run in test.html.
chrome.action.onClicked.addListener(() => chrome.tabs.create({url: chrome.runtime.getURL('test.html')}));
