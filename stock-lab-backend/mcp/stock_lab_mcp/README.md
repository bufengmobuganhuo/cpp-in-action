# Stock Lab remote MCP service

This service exposes read-only portfolio tools over Streamable HTTP and provides the OAuth authorization-code + PKCE flow used by the ChatGPT plugin. It uses the existing email verification and login endpoints; it does not create an anonymous account or accept a token supplied in a prompt.

## Runtime configuration

Copy `.env.example` to `/etc/stock-lab-mcp/mcp.env` (or another private path referenced by systemd) and set:

- `STOCK_LAB_MCP_PUBLIC_URL`: public HTTPS origin, without `/mcp`.
- `STOCK_LAB_BACKEND_URL`: HTTPS API origin for the C++ backend.
- `STOCK_LAB_AI_JWT_SECRET`: same random secret configured on the C++ backend, at least 32 characters.
- `STOCK_LAB_MCP_STATE_DB`: persistent local path for OAuth client registrations.
- `STOCK_LAB_VERIFY_TLS=true` in production.

Configure the C++ backend with `JWT_SECRET`, `STOCK_LAB_AI_JWT_SECRET`, and `STOCK_LAB_MCP_AUDIENCE`. The audience value must exactly equal `STOCK_LAB_MCP_PUBLIC_URL`. Keep the JWT keys out of Git and out of the plugin ZIP.

The authorization-code and pending-login state is held in process memory, so run one Uvicorn worker. OAuth client registrations persist in SQLite. Keep the service code and virtual environment outside the backend release directory, for example under `/opt/stock-lab-mcp/current` and `/opt/stock-lab-mcp/venv`. The service is stateless for portfolio data and does not cache backend responses.

## Run locally

```sh
python3 -m venv .venv
. .venv/bin/activate
pip install -r requirements.txt
uvicorn server:app --host 127.0.0.1 --port 8090
```

The local HTTP endpoint is `http://127.0.0.1:8090/mcp`; ChatGPT needs a public HTTPS endpoint, normally provided by Nginx proxying to this process. Do not expose the service over plain HTTP on the public Internet.

## OAuth behavior

The server publishes MCP protected-resource and OAuth authorization-server metadata, accepts dynamic client registration, enforces PKCE S256, validates the resource/audience, and redirects only to registered HTTPS ChatGPT connector URLs. The user enters their email and emailed verification code on the provider-hosted authorization page. The service then exchanges the login JWT for a 30-day `portfolio:read` JWT and returns that scoped token to ChatGPT. The login JWT is never returned to ChatGPT.

The backend rejects the scoped token on every method except GET and on every path except the five portfolio read routes. Rotating `STOCK_LAB_AI_JWT_SECRET` revokes all currently issued read-only tokens. Users can disconnect the plugin in ChatGPT; for immediate global revocation, rotate this key and restart both services.

## Tools

- `get_positions`
- `get_transaction_plans`
- `get_transactions`
- `get_plan_statistics`

Amounts remain strings. Transactions use an exclusive `lastId` cursor; the tool returns `nextLastId` and `hasMore` for pagination.

## Build the plugin ZIP

Once the service is deployed, from this directory run:

```sh
python3 package_plugin.py --mcp-url https://mcp.example.com/mcp --output ./stock-lab-portfolio.zip
```

Upload the generated ZIP in the ChatGPT plugin interface. The ZIP contains only the manifest, MCP endpoint configuration, and skill instructions; it contains no backend code or secrets.
