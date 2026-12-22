// Test only: pin the fixture tab to the agent named First, as a click in the popup would.
chrome.tabs.onUpdated.addListener(async (tabId, change, tab) => {
    if (change.status !== 'complete' || tab.url !== FIXTURE_URL) return;
    for (;;) {
        try {
            const workspace = (await listAgents()).find(item => item.agents.some(agent => agent.name === 'First'));
            const agent = workspace.agents.find(item => item.name === 'First');
            await pin(tabId, {workspace: {id: workspace.id, path: workspace.path}, agent: {id: agent.id, name: agent.name}});
            return;
        } catch (error) {
            console.log('test pin retry', error.message);
            await new Promise(resolve => setTimeout(resolve, 200));
        }
    }
});
