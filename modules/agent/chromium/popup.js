// Choose the agent that receives feedback from the current tab.
const {MESSAGE} = ClankerProtocol;
const status = document.getElementById('status');
const list = document.getElementById('workspaces');

async function call(message) {
    const response = await chrome.runtime.sendMessage(message);
    if (!response?.ok) throw new Error(response?.error ?? 'The extension did not answer.');
    return response.value;
}

function showError(error) {
    status.hidden = false;
    status.className = 'error';
    status.textContent = error.message;
    const retry = document.createElement('button');
    retry.id = 'retry';
    retry.type = 'button';
    retry.textContent = 'Retry';
    retry.addEventListener('click', load);
    status.append(' ', retry);
}

function folderName(path) {
    return path.split(/[\\/]/).filter(Boolean).pop() ?? path;
}

function render(tabId, workspaces, pinned) {
    list.replaceChildren();
    const pinBox = document.getElementById('pin');
    pinBox.hidden = !pinned;
    if (pinned) document.getElementById('pinned').textContent = 'Sending to ' + pinned.agent.name;
    const agents = workspaces.reduce((count, workspace) => count + workspace.agents.length, 0);
    status.hidden = agents > 0;
    status.className = '';
    status.textContent = 'Clanker has no agents. Create one in Clanker first.';
    for (const workspace of workspaces) {
        if (!workspace.agents.length) continue;
        const section = document.createElement('section');
        const heading = document.createElement('h2');
        heading.textContent = folderName(workspace.path);
        heading.title = workspace.path;
        section.append(heading);
        for (const agent of workspace.agents) {
            const button = document.createElement('button');
            button.type = 'button';
            button.className = 'agent';
            button.dataset.workspace = workspace.id;
            button.dataset.agent = agent.id;
            if (pinned?.workspace.path === workspace.path && pinned.agent.id === agent.id) button.classList.add('pinned');
            const name = document.createElement('span');
            name.textContent = agent.name;
            const state = document.createElement('small');
            state.textContent = agent.running ? '' : 'stopped';
            button.append(name, state);
            button.addEventListener('click', async () => {
                const recipient = {
                    workspace: {id: workspace.id, path: workspace.path},
                    agent: {id: agent.id, name: agent.name},
                };
                try {
                    await call({type: MESSAGE.pin, tabId, recipient});
                    window.close();
                } catch (error) {
                    showError(error);
                }
            });
            section.append(button);
        }
        list.append(section);
    }
}

async function load() {
    status.hidden = false;
    status.className = '';
    status.textContent = 'Loading agents...';
    try {
        const [tab] = await chrome.tabs.query({active: true, currentWindow: true});
        const pinned = await call({type: MESSAGE.pinned, tabId: tab.id});
        document.getElementById('stop').onclick = async () => {
            await call({type: MESSAGE.unpin, tabId: tab.id});
            window.close();
        };
        render(tab.id, await call({type: MESSAGE.agents}), pinned);
    } catch (error) {
        showError(error);
    }
}

load();
