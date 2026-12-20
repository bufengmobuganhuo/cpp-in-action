"""Remote MCP and OAuth bridge for Stock Lab."""

from __future__ import annotations

import asyncio
import base64
from contextlib import asynccontextmanager
import hashlib
import html
import json
import os
import re
import secrets
import sqlite3
import time
from contextvars import ContextVar
from dataclasses import dataclass
from pathlib import Path
from typing import Any
from urllib.parse import urlencode, urlparse
from datetime import date

import httpx
import jwt
from mcp.server.fastmcp import FastMCP
from mcp.server.transport_security import TransportSecuritySettings
from dotenv import load_dotenv
from starlette.applications import Starlette
from starlette.middleware import Middleware
from starlette.requests import Request
from starlette.responses import HTMLResponse, JSONResponse, RedirectResponse, Response
from starlette.routing import Mount, Route

load_dotenv()


def env(name: str) -> str:
    value = os.environ.get(name, "").strip()
    if not value:
        raise RuntimeError(f"Missing required environment variable: {name}")
    return value


BACKEND_URL = env("STOCK_LAB_BACKEND_URL").rstrip("/")
PUBLIC_URL = env("STOCK_LAB_MCP_PUBLIC_URL").rstrip("/")
AI_JWT_SECRET = env("STOCK_LAB_AI_JWT_SECRET")
if len(AI_JWT_SECRET) < 32:
    raise RuntimeError("STOCK_LAB_AI_JWT_SECRET must contain at least 32 characters")
STATE_DB = os.environ.get("STOCK_LAB_MCP_STATE_DB", "./stock-lab-mcp-state.sqlite3")
VERIFY_TLS = os.environ.get("STOCK_LAB_VERIFY_TLS", "true").lower() not in {"0", "false", "no"}
ALLOWED_REDIRECT_HOSTS = {"chatgpt.com", "chat.openai.com"}
if urlparse(PUBLIC_URL).scheme != "https" or not urlparse(PUBLIC_URL).hostname:
    raise RuntimeError("STOCK_LAB_MCP_PUBLIC_URL must be a public HTTPS origin")
if urlparse(PUBLIC_URL).path not in {"", "/"}:
    raise RuntimeError("STOCK_LAB_MCP_PUBLIC_URL must not contain a path")
PUBLIC_HOST = urlparse(PUBLIC_URL).hostname
if not PUBLIC_HOST:
    raise RuntimeError("STOCK_LAB_MCP_PUBLIC_URL must include a hostname")
backend_parsed = urlparse(BACKEND_URL)
if backend_parsed.scheme != "https" and backend_parsed.hostname not in {"127.0.0.1", "localhost", "::1"}:
    raise RuntimeError("STOCK_LAB_BACKEND_URL must use HTTPS outside local development")
RESOURCE_METADATA_URL = f"{PUBLIC_URL}/.well-known/oauth-protected-resource"
AUTHORIZATION_METADATA_URL = f"{PUBLIC_URL}/.well-known/oauth-authorization-server"
AI_SCOPES = ("portfolio:read", "portfolio:write")
AI_SCOPE = " ".join(AI_SCOPES)
ACCESS_TOKEN_CONTEXT: ContextVar[str | None] = ContextVar("stock_lab_access_token", default=None)


@dataclass
class OAuthTransaction:
    client_id: str
    redirect_uri: str
    state: str
    code_challenge: str
    resource: str
    scope: str
    created_at: float
    email: str = ""
    code_sent: bool = False


@dataclass
class AuthorizationCode:
    client_id: str
    redirect_uri: str
    code_challenge: str
    resource: str
    scope: str
    access_token: str
    expires_at: int
    created_at: float


transactions: dict[str, OAuthTransaction] = {}
authorization_codes: dict[str, AuthorizationCode] = {}
state_lock = asyncio.Lock()


def initialize_store() -> None:
    state_parent = Path(STATE_DB).expanduser().resolve().parent
    state_parent.mkdir(parents=True, exist_ok=True)
    with sqlite3.connect(STATE_DB) as db:
        db.execute(
            "CREATE TABLE IF NOT EXISTS oauth_clients "
            "(client_id TEXT PRIMARY KEY, redirect_uris TEXT NOT NULL, created_at INTEGER NOT NULL)"
        )
        db.commit()
    Path(STATE_DB).expanduser().resolve().chmod(0o600)


def clean_ephemeral_state() -> None:
    now = time.time()
    for key, tx in list(transactions.items()):
        if now - tx.created_at > 600:
            transactions.pop(key, None)
    for key, auth_code in list(authorization_codes.items()):
        if now - auth_code.created_at > 300:
            authorization_codes.pop(key, None)


def valid_chatgpt_redirect(uri: str) -> bool:
    parsed = urlparse(uri)
    return (
        parsed.scheme == "https"
        and parsed.hostname in ALLOWED_REDIRECT_HOSTS
        and (parsed.path.startswith("/connector/") or
             parsed.path == "/connector_platform_oauth_redirect")
        and not parsed.username
        and not parsed.password
        and not parsed.fragment
    )


def json_error(error: str, status: int = 400) -> JSONResponse:
    return JSONResponse({"error": error}, status_code=status, headers={"Cache-Control": "no-store"})


def page(title: str, contents: str, status: int = 200) -> HTMLResponse:
    return HTMLResponse(
        "<!doctype html><html lang='zh-CN'><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width, initial-scale=1'>"
        f"<title>{html.escape(title)}</title><body style='font:16px system-ui;max-width:34rem;"
        "margin:4rem auto;padding:0 1rem;color:#222'>"
        f"<h1 style='font-size:1.4rem'>{html.escape(title)}</h1>{contents}</body></html>",
        status_code=status,
        headers={"Cache-Control": "no-store", "Referrer-Policy": "no-referrer"},
    )


def html_form(tx_id: str, email: str = "", sent: bool = False, error: str = "") -> HTMLResponse:
    safe_tx = html.escape(tx_id, quote=True)
    safe_email = html.escape(email, quote=True)
    message = "<p>验证码已发送，请查收邮件。</p>" if sent else ""
    error_block = f"<p role='alert' style='color:#b42318'>{html.escape(error)}</p>" if error else ""
    contents = (
        "<p>登录 Stock Lab 后，ChatGPT 可以读取投资组合并在你确认 HTTP 请求后新增交易记录。</p>"
        f"{message}{error_block}<form method='post' action='/authorize'>"
        f"<input type='hidden' name='tx_id' value='{safe_tx}'>"
        "<label>邮箱<br><input required type='email' name='email' autocomplete='email' "
        f"value='{safe_email}' style='width:100%;padding:.6rem'></label><br><br>"
        "<button name='action' value='send_code' type='submit' formnovalidate>发送验证码</button><br><br>"
        "<label>邮箱验证码<br><input required inputmode='numeric' name='verify_code' "
        "autocomplete='one-time-code' style='width:100%;padding:.6rem'></label><br><br>"
        "<button name='action' value='authorize' type='submit'>授权读取和新增交易记录</button></form>"
    )
    return page("连接 Stock Lab", contents)


def result_data(payload: Any) -> Any:
    if not isinstance(payload, dict):
        raise RuntimeError("Unexpected response from Stock Lab backend")
    if payload.get("code") != 0:
        msg = str(payload.get("msg", "backend request failed"))
        raise RuntimeError(f"Stock Lab backend rejected the request: {msg}")
    return payload.get("data")


async def backend_post(path: str, body: dict[str, Any], token: str | None = None) -> dict[str, Any]:
    headers = {"Accept": "application/json"}
    if token:
        headers["Authorization"] = f"Bearer {token}"
    async with httpx.AsyncClient(timeout=20, verify=VERIFY_TLS) as client:
        response = await client.post(f"{BACKEND_URL}{path}", json=body, headers=headers)
    response.raise_for_status()
    payload = response.json()
    result_data(payload)
    return payload


async def backend_get(path: str, params: dict[str, Any] | None = None) -> Any:
    token = ACCESS_TOKEN_CONTEXT.get()
    if not token:
        raise RuntimeError("No authenticated Stock Lab access token")
    async with httpx.AsyncClient(timeout=30, verify=VERIFY_TLS) as client:
        response = await client.get(
            f"{BACKEND_URL}{path}",
            params=params,
            headers={"Accept": "application/json", "Authorization": f"Bearer {token}"},
        )
    response.raise_for_status()
    return result_data(response.json())


async def backend_post_authenticated(path: str, body: dict[str, Any]) -> Any:
    token = ACCESS_TOKEN_CONTEXT.get()
    if not token:
        raise RuntimeError("No authenticated Stock Lab access token")
    async with httpx.AsyncClient(timeout=30, verify=VERIFY_TLS) as client:
        response = await client.post(
            f"{BACKEND_URL}{path}", json=body,
            headers={"Accept": "application/json", "Authorization": f"Bearer {token}"},
        )
    response.raise_for_status()
    return result_data(response.json())


def decode_ai_token(token: str) -> dict[str, Any]:
    claims = jwt.decode(
        token,
        AI_JWT_SECRET,
        algorithms=["HS512"],
        audience=PUBLIC_URL,
        issuer="stock-lab-backend",
        options={"require": ["sub", "exp", "iat", "iss", "aud", "scope", "read_only"]},
    )
    if claims.get("scope") != AI_SCOPE or claims.get("read_only") is not False:
        raise jwt.InvalidTokenError("read/write scope is required")
    return claims


class MCPAuthMiddleware:
    def __init__(self, app: Any):
        self.app = app

    async def __call__(self, scope: dict[str, Any], receive: Any, send: Any) -> None:
        if scope["type"] != "http" or not scope.get("path", "").startswith("/mcp"):
            await self.app(scope, receive, send)
            return

        headers = {key.lower(): value for key, value in scope.get("headers", [])}
        raw = headers.get(b"authorization", b"").decode("latin-1")
        if not raw.startswith("Bearer "):
            await self._unauthorized(send)
            return
        token = raw[7:].strip()
        try:
            decode_ai_token(token)
        except Exception:
            await self._unauthorized(send)
            return

        marker = ACCESS_TOKEN_CONTEXT.set(token)
        try:
            await self.app(scope, receive, send)
        finally:
            ACCESS_TOKEN_CONTEXT.reset(marker)

    @staticmethod
    async def _unauthorized(send: Any) -> None:
        body = b'{"error":"authorization_required"}'
        challenge = f'Bearer resource_metadata="{RESOURCE_METADATA_URL}", scope="{AI_SCOPE}"'
        await send({"type": "http.response.start", "status": 401, "headers": [
            (b"content-type", b"application/json"),
            (b"cache-control", b"no-store"),
            (b"www-authenticate", challenge.encode("latin-1")),
        ]})
        await send({"type": "http.response.body", "body": body})


mcp = FastMCP(
    "Stock Lab Portfolio",
    stateless_http=True,
    transport_security=TransportSecuritySettings(
        enable_dns_rebinding_protection=True,
        allowed_hosts=[PUBLIC_HOST, f"{PUBLIC_HOST}:*"],
    ),
)


@mcp.tool()
async def get_positions() -> dict[str, Any]:
    """Return the signed-in user's current holdings and portfolio P/L.

    Top-level fields: totalNetInvestmentAmount is net capital in open holdings
    with a current quote; totalFloatingProfit is the sum of totalProfit for
    returned open holdings;
    cumulativeProfit includes open-position value and closed-position results;
    positionDetails contains currently held symbols with available quotes. Monetary and
    quantity values are decimal strings. In each detail, totalProfit is the
    backend's P/L for the current holding, cumulativeProfit is that symbol's
    cumulative P/L including closed shares, dilutedCost is per-share net cost,
    positionQuantity is the open quantity, netInvestmentAmount is net capital,
    commission is accumulated fees, ratio is a fraction of net portfolio
    investment (multiply by 100 for percent), latestPrice is the latest quote,
    refReturnRate and trueReturnRate are percentages, and createdAt/updatedAt
    are local database timestamps. A holding with no current quote is omitted
    from positionDetails and from quote-dependent totals.
    """
    return await backend_get("/api/position-snapshot/list")


@mcp.tool()
async def get_transaction_plans(page_num: int = 1, page_size: int = 50) -> dict[str, Any]:
    """Read one page of the signed-in user's visible dollar-cost-averaging plans.

    Returns pageNum, pageSize, total (matching plan count), and data (plans).
    Each plan has id, symbol, amount (per-occurrence target, decimal string),
    frequency (DAILY, WEEKLY, or MONTHLY), frequencyDesc (human-readable
    schedule), optional weekDay/weekOrder for weekly or monthly schedules,
    remindTime (HH:mm local time), startDate (YYYY-MM-DD), nextExecuteTime
    (local timestamp), and enabled (boolean). page_num is 1-based; page_size
    must be 1..100. Request later pages until pageNum * pageSize >= total.
    """
    if page_num < 1 or page_size < 1 or page_size > 100:
        raise ValueError("page_num must be positive; page_size must be from 1 to 100")
    data = await backend_get(
        "/api/transaction/plan/list", {"pageNum": page_num, "pageSize": page_size}
    )
    return data if isinstance(data, dict) else {"data": data}


@mcp.tool()
async def get_transactions(
    start_date: str,
    end_date: str,
    plan_id: int | None = None,
    page_size: int = 50,
    last_id: int = 9223372036854775807,
    symbol: str | None = None,
) -> dict[str, Any]:
    """Read transactions in an inclusive date range, optionally for one symbol or plan.

    symbol is an exact ticker match, case-insensitive. Do not combine a
    nonblank symbol with plan_id. Use the same filters on each cursor page.

    Use summary for totals across the entire filtered range, including records
    outside this page. For totals alone, request page_size=1 once. Never sum
    summaries across pages. summary contains transactionCount (integer),
    totalBuyAmount, totalSellAmount, totalBuyQty, totalSellQty, commission,
    netQty (bought minus sold), and netInvestmentAmount (buy amount minus
    sell amount plus commission).

    currentMarketValue sums each symbol's net quantity times its latest
    quote. Net selling can make it negative. totalProfit is this value
    minus netInvestmentAmount. This values only the selected transactions
    at current prices, not historical account performance or realized P/L.
    refReturnRate and trueReturnRate are percentage strings (1.25 means
    1.25%), using totalBuyAmount and netInvestmentAmount respectively.
    A nonpositive denominator makes that rate null. If a required quote
    is unavailable, all four fields are null. Older servers may omit them
    or summary itself. Never interpret null or missing values as zero.

    Also returns pageNum, pageSize, total (matching IDs below last_id),
    data (records), nextLastId, and hasMore. Each record has id, symbol,
    filledDateTime (local timestamp), filledQty, filledPrice, filledAmount,
    commission (decimal strings), action (BUY or SELL), planId, and remark.
    Dates use YYYY-MM-DD and both endpoints are included. Results are sorted
    by descending ID. To fetch more, pass nextLastId as last_id. It is an
    exclusive cursor. Continue while hasMore is true. Monetary and quantity
    values are decimal strings; remark is user-provided text.
    """
    if page_size < 1 or page_size > 100:
        raise ValueError("page_size must be from 1 to 100")
    if not start_date or not end_date:
        raise ValueError("start_date and end_date are required in YYYY-MM-DD format")
    try:
        start_value = date.fromisoformat(start_date)
        end_value = date.fromisoformat(end_date)
    except ValueError as exc:
        raise ValueError("dates must use YYYY-MM-DD format") from exc
    if end_value < start_value:
        raise ValueError("end_date must not be earlier than start_date")
    ticker = symbol.strip().upper() if symbol is not None else ""
    if ticker and plan_id is not None:
        raise ValueError("symbol and plan_id cannot be used together")
    path = "/api/transaction/record/list-by-plan" if plan_id is not None else "/api/transaction/record/list"
    params: dict[str, Any] = {
        "startDate": start_date,
        "endDate": end_date,
        "lastId": last_id,
        "pageSize": page_size,
    }
    if plan_id is not None:
        params["planId"] = plan_id
    if ticker:
        params["symbol"] = ticker
    data = await backend_get(path, params)
    if not isinstance(data, dict):
        return {"data": data}
    rows = data.get("data", [])
    ids: list[int] = []
    for row in rows if isinstance(rows, list) else []:
        try:
            ids.append(int(row["id"]))
        except (KeyError, TypeError, ValueError):
            pass
    # Preserve the backend's exact decimal strings and full-range summary.
    return {
        **data,
        "nextLastId": min(ids) if ids else None,
        "hasMore": bool(ids) and int(data.get("total", 0)) > len(rows),
    }


@mcp.tool()
async def get_plan_statistics(plan_id: int) -> dict[str, Any]:
    """Read aggregate statistics for one plan owned by the signed-in user.

    Returns totalInvestTimes (non-deleted transaction count), totalInvestAmount
    (sum of filled amounts), totalInvestQty (sum of filled quantities),
    totalInvestCommission (sum of commissions), and nextTargetValue (plan
    amount multiplied by transaction count plus one). Amount and quantity
    values are decimal strings. Aggregates include every action recorded for
    the plan, including SELL records.
    """
    if plan_id <= 0:
        raise ValueError("plan_id must be positive")
    data = await backend_get("/api/transaction/record/statistic", {"planId": plan_id})
    return data if isinstance(data, dict) else {"data": data}


@mcp.tool()
async def add_transaction(
    symbol: str,
    action: str,
    filled_price: str,
    filled_qty: str,
    commission: str = "0",
    filled_date_time: str | None = None,
    plan_id: int | None = None,
    remark: str | None = None,
) -> dict[str, Any]:
    """Add one confirmed BUY or SELL transaction to Stock Lab.

    The user must review and confirm the HTTP request fields before submission.
    symbol is the ticker; action is BUY or SELL; filled_price, filled_qty, and
    commission are decimal strings; filled_date_time uses YYYY-MM-DD HH:MM:SS;
    plan_id is optional. remark is optional user-provided text (at most 300
    characters); if the user supplies a remark, pass it through unchanged.
    Adding the record also updates the holding snapshot in the backend.
    """
    if not symbol.strip():
        raise ValueError("symbol is required")
    action = action.upper()
    if action not in {"BUY", "SELL"}:
        raise ValueError("action must be BUY or SELL")
    decimal_pattern = re.compile(r"^-?\d{1,10}(\.\d{1,5})?$")
    for name, value in (("filled_price", filled_price), ("filled_qty", filled_qty), ("commission", commission)):
        if not decimal_pattern.fullmatch(value):
            raise ValueError(f"{name} must have at most 10 integer and 5 fractional digits")
    if filled_date_time is not None and not re.fullmatch(r"\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}", filled_date_time):
        raise ValueError("filled_date_time must use YYYY-MM-DD HH:MM:SS")
    if plan_id is not None and plan_id <= 0:
        raise ValueError("plan_id must be positive")
    if remark is not None and len(remark) > 300:
        raise ValueError("remark must be at most 300 characters")
    body: dict[str, Any] = {
        "symbol": symbol.strip(), "action": action, "filledPrice": filled_price,
        "filledQty": filled_qty, "commission": commission,
    }
    if filled_date_time is not None:
        body["filledDateTime"] = filled_date_time
    if plan_id is not None:
        body["planId"] = plan_id
    if remark is not None:
        body["remark"] = remark
    data = await backend_post_authenticated("/api/transaction/record", body)
    return data if isinstance(data, dict) else {"result": data}


def oauth_client(client_id: str) -> list[str] | None:
    with sqlite3.connect(STATE_DB) as db:
        row = db.execute(
            "SELECT redirect_uris FROM oauth_clients WHERE client_id = ?", (client_id,)
        ).fetchone()
    return json.loads(row[0]) if row else None


async def protected_resource(_: Request) -> JSONResponse:
    return JSONResponse({
        "resource": PUBLIC_URL,
        "authorization_servers": [PUBLIC_URL],
        "scopes_supported": list(AI_SCOPES),
        "resource_documentation": f"{PUBLIC_URL}/",
    }, headers={"Cache-Control": "public, max-age=300"})


async def authorization_server_metadata(_: Request) -> JSONResponse:
    return JSONResponse({
        "issuer": PUBLIC_URL,
        "authorization_response_iss_parameter_supported": True,
        "authorization_endpoint": f"{PUBLIC_URL}/authorize",
        "token_endpoint": f"{PUBLIC_URL}/token",
        "registration_endpoint": f"{PUBLIC_URL}/register",
        "client_id_metadata_document_supported": False,
        "token_endpoint_auth_methods_supported": ["none"],
        "grant_types_supported": ["authorization_code"],
        "response_types_supported": ["code"],
        "code_challenge_methods_supported": ["S256"],
        "scopes_supported": list(AI_SCOPES),
    }, headers={"Cache-Control": "public, max-age=300"})


async def register_client(request: Request) -> JSONResponse:
    try:
        body = await request.json()
        redirect_uris = body.get("redirect_uris")
        if not isinstance(redirect_uris, list) or not redirect_uris:
            return json_error("invalid_redirect_uri")
        if any(not isinstance(uri, str) or not valid_chatgpt_redirect(uri) for uri in redirect_uris):
            return json_error("invalid_redirect_uri")
        client_id = "stocklab-" + secrets.token_urlsafe(24)
        with sqlite3.connect(STATE_DB) as db:
            db.execute(
                "INSERT INTO oauth_clients(client_id, redirect_uris, created_at) VALUES (?, ?, ?)",
                (client_id, json.dumps(redirect_uris), int(time.time())),
            )
            db.commit()
        return JSONResponse({
            "client_id": client_id,
            "client_name": str(body.get("client_name") or "ChatGPT Stock Lab"),
            "redirect_uris": redirect_uris,
            "grant_types": ["authorization_code"],
            "response_types": ["code"],
            "token_endpoint_auth_method": "none",
        }, status_code=201, headers={"Cache-Control": "no-store"})
    except Exception:
        return json_error("invalid_client_metadata")


def oauth_error_redirect(uri: str, state: str, error: str) -> RedirectResponse:
    query = {"error": error, "state": state, "iss": PUBLIC_URL}
    separator = "&" if "?" in uri else "?"
    return RedirectResponse(uri + separator + urlencode(query), status_code=302)


async def authorize(request: Request) -> Response:
    if request.method == "GET":
        query = request.query_params
        client_id = query.get("client_id", "")
        redirect_uri = query.get("redirect_uri", "")
        registered = oauth_client(client_id)
        if registered is None or redirect_uri not in registered:
            return json_error("invalid_client")
        if query.get("response_type") != "code":
            return oauth_error_redirect(redirect_uri, query.get("state", ""), "unsupported_response_type")
        if query.get("code_challenge_method") != "S256" or not query.get("code_challenge"):
            return oauth_error_redirect(redirect_uri, query.get("state", ""), "invalid_request")
        if re.fullmatch(r"[A-Za-z0-9_-]{43,128}", query.get("code_challenge", "")) is None:
            return oauth_error_redirect(redirect_uri, query.get("state", ""), "invalid_request")
        resource = query.get("resource", "")
        if resource != PUBLIC_URL:
            return oauth_error_redirect(redirect_uri, query.get("state", ""), "invalid_target")
        requested_scopes = set(query.get("scope", AI_SCOPE).split())
        if requested_scopes - set(AI_SCOPES):
            return oauth_error_redirect(redirect_uri, query.get("state", ""), "invalid_scope")
        if not query.get("state"):
            return oauth_error_redirect(redirect_uri, "", "invalid_request")
        tx_id = secrets.token_urlsafe(32)
        async with state_lock:
            clean_ephemeral_state()
            transactions[tx_id] = OAuthTransaction(
                client_id=client_id,
                redirect_uri=redirect_uri,
                state=query["state"],
                code_challenge=query["code_challenge"],
                resource=resource,
                scope=AI_SCOPE,
                created_at=time.time(),
            )
        return html_form(tx_id)

    form = await request.form()
    tx_id = str(form.get("tx_id", ""))
    action = str(form.get("action", ""))
    email = str(form.get("email", "")).strip()
    async with state_lock:
        tx = transactions.get(tx_id)
    if tx is None or time.time() - tx.created_at > 600:
        return page("授权已过期", "<p>请返回 ChatGPT 重新发起连接。</p>", status=400)
    if tx.email and tx.email != email:
        return html_form(tx_id, email, error="邮箱与验证码请求不一致。")

    if action == "send_code":
        if not email:
            return html_form(tx_id, error="请输入邮箱。")
        try:
            await backend_post("/api/auth/verifyCode", {"email": email, "verifyCode": ""})
        except Exception:
            return html_form(tx_id, email, error="无法发送验证码，请检查邮箱或稍后重试。")
        tx.email = email
        tx.code_sent = True
        return html_form(tx_id, email, sent=True)

    if action != "authorize" or not tx.code_sent:
        return html_form(tx_id, email, error="请先申请邮箱验证码。")
    verify_code = str(form.get("verify_code", "")).strip()
    if re.fullmatch(r"[0-9]{6}", verify_code) is None:
        return html_form(tx_id, email, sent=True, error="请输入 6 位数字验证码。")
    try:
        login_payload = await backend_post(
            "/api/auth/login", {"email": email, "verifyCode": verify_code}
        )
        full_token = str(result_data(login_payload)["token"])
        ai_payload = await backend_post("/api/auth/ai-token", {}, token=full_token)
        ai_data = result_data(ai_payload)
        read_token = str(ai_data["accessToken"])
        claims = decode_ai_token(read_token)
    except Exception:
        return html_form(tx_id, email, sent=True, error="验证码无效或授权失败，请重新申请验证码。")

    code = secrets.token_urlsafe(32)
    async with state_lock:
        transactions.pop(tx_id, None)
        authorization_codes[hashlib.sha256(code.encode()).hexdigest()] = AuthorizationCode(
            client_id=tx.client_id,
            redirect_uri=tx.redirect_uri,
            code_challenge=tx.code_challenge,
            resource=tx.resource,
            scope=tx.scope,
            access_token=read_token,
            expires_at=int(claims["exp"]),
            created_at=time.time(),
        )
    query = {"code": code, "state": tx.state, "iss": PUBLIC_URL}
    separator = "&" if "?" in tx.redirect_uri else "?"
    return RedirectResponse(tx.redirect_uri + separator + urlencode(query), status_code=302)


async def token(request: Request) -> JSONResponse:
    form = await request.form()
    if str(form.get("grant_type", "")) != "authorization_code":
        return json_error("unsupported_grant_type")
    code = str(form.get("code", ""))
    client_id = str(form.get("client_id", ""))
    redirect_uri = str(form.get("redirect_uri", ""))
    verifier = str(form.get("code_verifier", ""))
    resource = str(form.get("resource", ""))
    key = hashlib.sha256(code.encode()).hexdigest()
    async with state_lock:
        record = authorization_codes.get(key)
    if record is None or time.time() - record.created_at > 300:
        return json_error("invalid_grant")
    challenge = base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest()).rstrip(b"=").decode()
    if (re.fullmatch(r"[A-Za-z0-9._~-]{43,128}", verifier) is None or
        record.client_id != client_id or record.redirect_uri != redirect_uri or
        record.code_challenge != challenge or record.resource != resource or resource != PUBLIC_URL):
        return json_error("invalid_grant")
    async with state_lock:
        authorization_codes.pop(key, None)
    return JSONResponse({
        "access_token": record.access_token,
        "token_type": "Bearer",
        "expires_in": max(0, record.expires_at - int(time.time())),
        "scope": record.scope,
    }, headers={"Cache-Control": "no-store", "Pragma": "no-cache"})


async def health(_: Request) -> JSONResponse:
    return JSONResponse({"status": "ok"})


initialize_store()
protocol_app = mcp.streamable_http_app()


@asynccontextmanager
async def lifespan(_: Starlette):
    # A mounted Starlette sub-application does not run its own lifespan.
    # Start the MCP session manager from the host application instead.
    async with mcp.session_manager.run():
        yield


app = Starlette(
    routes=[
        Route("/healthz", health, methods=["GET"]),
        Route("/.well-known/oauth-protected-resource", protected_resource, methods=["GET"]),
        Route("/.well-known/oauth-authorization-server", authorization_server_metadata, methods=["GET"]),
        Route("/register", register_client, methods=["POST"]),
        Route("/authorize", authorize, methods=["GET", "POST"]),
        Route("/token", token, methods=["POST"]),
        # FastMCP's app already serves its protocol endpoint at /mcp.
        # Mount it at the root after the OAuth routes to preserve that path.
        Mount("/", app=protocol_app),
    ],
    middleware=[Middleware(MCPAuthMiddleware)],
    lifespan=lifespan,
)
