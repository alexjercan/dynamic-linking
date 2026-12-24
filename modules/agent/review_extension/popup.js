// Choose the agent that receives feedback from the current tab.
const {MESSAGE} = ClankerProtocol;
const status = document.getElementById('status');
const list = document.getElementById('workspaces');

async function call(message) {
    const response = await chrome.runtime.sendMessage(message);
    if (!response?.ok) throw new Error(response?.error ?? 'The extension did not answer.');
    return response.value;
}

// Change the review of the tab, then return the user to the page.
async function finish(message) {
    try {
        await call(message);
        window.close();
    } catch (error) {
        showError(error);
    }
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

// The controls of a pinned tab. They must also work when no app is running.
function renderPin(tabId, pinned) {
    const pinBox = document.getElementById('pin');
    pinBox.hidden = !pinned;
    if (pinned) {
        const name = document.getElementById('pinned');
        name.textContent = name.title = (pinned.paused ? 'Paused: ' : 'Sending to ') + pinned.agent.name;
        const toggle = document.getElementById('toggle');
        toggle.textContent = pinned.paused ? 'Resume' : 'Pause';
        toggle.onclick = () => finish({type: pinned.paused ? MESSAGE.resume : MESSAGE.pause, tabId});
        document.getElementById('stop').onclick = () => finish({type: MESSAGE.unpin, tabId});
    }
}

function samePin(pinned, workspace, agent) {
    return pinned?.workspace.id === workspace.id && pinned.workspace.path === workspace.path && pinned.agent.id === agent.id;
}

function render(tabId, {app, workspaces}, pinned) {
    document.getElementById('title').textContent = `Review with ${app}`;
    list.replaceChildren();
    const agents = workspaces.reduce((count, workspace) => count + workspace.agents.length, 0);
    const found = workspaces.some(workspace => workspace.agents.some(agent => samePin(pinned, workspace, agent)));
    status.hidden = agents > 0 && (!pinned || found);
    status.className = '';
    status.textContent = agents ? `${pinned?.agent.name} is not in ${app}. Choose an agent for this tab.`
        : `${app} has no agents. Create one in ${app} first.`;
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
            if (samePin(pinned, workspace, agent)) button.classList.add('pinned');
            const name = document.createElement('span');
            name.textContent = agent.name;
            const state = document.createElement('small');
            state.textContent = agent.running ? '' : 'stopped';
            button.append(name, state);
            button.addEventListener('click', () => finish({type: MESSAGE.pin, tabId, recipient: {
                workspace: {id: workspace.id, path: workspace.path},
                agent: {id: agent.id, name: agent.name},
            }}));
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
        renderPin(tab.id, pinned);
        const reply = await call({type: MESSAGE.agents});
        // The app updates these files, but the browser keeps the old background script until a reload.
        if (!reply.app) throw new Error('Clanker Review was updated. Click its reload icon on the extensions page.');
        render(tab.id, reply, pinned);
    } catch (error) {
        showError(error);
    }
}

load();
