browser.userScripts.onBeforeScript.addListener(script => {
    script.defineGlobals({
        describeFixture: name => script.metadata.label + '-' + name,
        details: () => script.export({number: script.metadata.count, from: 'api'}),
        later: async () => script.export({number: script.metadata.count + 1})
    });
});
