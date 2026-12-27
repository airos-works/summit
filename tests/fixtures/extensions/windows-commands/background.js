// Use with the Windows fixture server in a disposable profile only.
chrome.action.onClicked.addListener(async tab => {
    const match = /^http:\/\/(10\.0\.2\.2|127\.0\.0\.1):18989\/commands$/.exec(tab.url)
    if (!match) return
    const origin = 'http://' + match[1] + ':18989'
    const results = []
    async function check(name, test) {
        try {
            results.push(name + '=' + (await test() ? 'pass' : 'fail'))
        } catch (e) {
            results.push(name + '=' + e.message)
        }
    }
    await check('management', async () => (await chrome.management.getAll()).some(e => e.name === 'Summit command checks'))
    await check('private', async () => !(await chrome.tabs.query({})).some(t => t.incognito || t.url === origin + '/private'))
    const other = await chrome.tabs.create({url: origin + '/tab', active: false})
    await check('groups', async () => {
        const id = await chrome.tabs.group({tabIds: [other.id]})
        await chrome.tabGroups.update(id, {title: 'Checks', color: 'green'})
        const group = await chrome.tabGroups.get(id)
        return group.title === 'Checks' && group.color === 'green'
    })
    let discarded
    await check('discard', async () => {
        discarded = await chrome.tabs.discard(other.id)
        return discarded.discarded
    })
    await check('sessions', async () => {
        await chrome.tabs.remove(discarded.id)
        await new Promise(resolve => setTimeout(resolve, 1000))
        const closed = await chrome.sessions.getRecentlyClosed({maxResults: 1})
        if (closed[0].tab.url !== origin + '/tab') return false
        return (await chrome.sessions.restore(closed[0].tab.sessionId)).tab.url === origin + '/tab'
    })
    await check('windows', async () => {
        const urls = [origin + '/first', origin + '/second']
        const win = await chrome.windows.create({url: urls})
        await new Promise(resolve => setTimeout(resolve, 1500))
        // Confirm closing the two fixture tabs if prompted.
        await chrome.windows.remove(win.id)
        const closed = await chrome.sessions.getRecentlyClosed({maxResults: 1})
        if (closed[0].window.tabs.length !== 2) return false
        const restored = await chrome.sessions.restore(closed[0].window.sessionId)
        return urls.every((url, index) => restored.window.tabs[index].url === url)
    })
    await check('downloads', async () => {
        const id = await chrome.downloads.download({url: origin + '/slow', filename: 'command-test.txt', saveAs: false})
        const files = await chrome.downloads.search({id})
        await chrome.downloads.cancel(id)
        return files.length === 1 && files[0].id === id
    })
    await check('data', async () => {
        await chrome.browsingData.remove({origins: [origin]}, {cookies: true, localStorage: true})
        await chrome.browsingData.removeCache({since: 0})
        return true
    })
    await chrome.tabs.create({url: origin + '/report?' + encodeURIComponent(results.join(' '))})
})
