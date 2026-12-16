import type { ExtensionAPI } from "@earendil-works/pi-coding-agent";

const SERVER_NAME = "clanker";
const URL_ENV = "CLANKER_MCP_URL";
const AUTHORIZATION_ENV = "CLANKER_MCP_AUTHORIZATION";

export default function (pi: ExtensionAPI) {
	const url = process.env[URL_ENV];
	const authorization = process.env[AUTHORIZATION_ENV];
	delete process.env[URL_ENV];
	delete process.env[AUTHORIZATION_ENV];

	if (!url || !authorization) throw new Error("Missing Clanker MCP launch settings");
	try {
		pi.registerMcpServer(SERVER_NAME, {
			url,
			headers: { Authorization: authorization },
			exposure: "direct",
		});
	} catch {
		throw new Error("Could not register the Clanker MCP server");
	}
}
