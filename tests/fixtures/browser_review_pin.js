// Test only: pin the fixture tab to the agent named First, as a click in the popup would.
chrome.tabs.onUpdated.addListener(async (tabId, change, tab) => {
    if (change.status !== 'complete' || tab.url !== FIXTURE_URL) return;
    for (;;) {
        try {
            const workspace = (await listAgents()).workspaces.find(item => item.agents.some(agent => agent.name === 'First'));
            const agent = workspace.agents.find(item => item.name === 'First');
            await pin(tabId, {workspace: {id: workspace.id, path: workspace.path}, agent: {id: agent.id, name: agent.name}});
            return;
        } catch (error) {
            console.log('test pin retry', error.message);
            await new Promise(resolve => setTimeout(resolve, 200));
        }
    }
});

// Test only: the page sets its title to a command, and gets the toolbar badge back.
const COMMANDS = {'clanker:pause': pause, 'clanker:resume': resume, 'clanker:stop': unpin};
chrome.tabs.onUpdated.addListener(async (tabId, change) => {
    const command = COMMANDS[change.title];
    if (!command) return;
    await command(tabId);
    const badge = await chrome.action.getBadgeText({tabId});
    await chrome.scripting.executeScript({target: {tabId}, args: [badge], func: text => {
        document.documentElement.dataset.badge = text;
    }});
});
