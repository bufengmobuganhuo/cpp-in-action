"""Exercise the published MCP tool with a mocked Stock Lab API."""

import os
import secrets
import tempfile
import unittest
from unittest.mock import patch


with tempfile.TemporaryDirectory() as state, patch.dict(os.environ, {
    "STOCK_LAB_BACKEND_URL": "http://localhost",
    "STOCK_LAB_MCP_PUBLIC_URL": "https://example.invalid",
    "STOCK_LAB_AI_JWT_SECRET": secrets.token_hex(32),
    "STOCK_LAB_MCP_STATE_DB": f"{state}/test.sqlite3",
    "PYTHON_DOTENV_DISABLED": "1",
}):
    import server


class TransactionsTest(unittest.IsolatedAsyncioTestCase):
    dates = {"start_date": "2026-12-01", "end_date": "2026-12-20"}

    async def test_symbol_pages_share_full_summary_and_keep_exact_decimals(self):
        summary = {
            "transactionCount": 2,
            "totalBuyAmount": "110.00001",
            "totalBuyQty": "1.00001",
            "totalSellAmount": "220.00003",
            "totalSellQty": "2.00002",
            "netQty": "-1.00001",
            "netInvestmentAmount": "-109.99002",
            "commission": "0.01000",
            "currentMarketValue": "-100.00000",
            "totalProfit": "9.99002",
            "refReturnRate": "9.08183",
            "trueReturnRate": None,
        }
        cursor = 9007199254740993
        pages = [
            {"total": 2, "data": [{"id": str(cursor)}], "summary": summary},
            {"total": 1, "data": [{"id": "17"}], "summary": summary},
        ]
        args = dict(self.dates, symbol=" goog ", page_size=1)
        with patch.object(server, "backend_get", side_effect=pages) as get:
            _, first = await server.mcp.call_tool("get_transactions", args)
            self.assertEqual(first["summary"], summary)
            self.assertEqual(first["nextLastId"], cursor)
            self.assertTrue(first["hasMore"])
            _, last = await server.mcp.call_tool("get_transactions", dict(args, last_id=cursor))
            self.assertEqual(last["summary"], summary)
            self.assertEqual(last["total"], 1)
            self.assertFalse(last["hasMore"])
            get.assert_awaited_with("/api/transaction/record/list", {
                "startDate": "2026-12-01", "endDate": "2026-12-20",
                "pageSize": 1, "lastId": cursor, "symbol": "GOOG",
            })

    async def test_empty_plan_and_legacy_response(self):
        empty = {"total": 0, "data": []}
        summary = {"transactionCount": 0, "netInvestmentAmount": "0.00000"}
        with patch.object(server, "backend_get", side_effect=[dict(empty, summary=summary), empty]) as get:
            page = await server.get_transactions(**self.dates, plan_id=42)
            path, params = get.await_args.args
            self.assertEqual(path, "/api/transaction/record/list-by-plan")
            self.assertEqual(params["planId"], 42)
            self.assertNotIn("symbol", params)
            self.assertEqual(page["summary"], summary)
            self.assertFalse(page["hasMore"])
            self.assertIsNone(page["nextLastId"])
            self.assertNotIn("summary", await server.get_transactions(**self.dates))

    async def test_missing_plan_quotes_keep_nulls(self):
        summary = dict(transactionCount=1, currentMarketValue=None,
                       totalProfit=None, refReturnRate=None, trueReturnRate=None)
        response = {"total": 1, "data": [{"id": "12"}], "summary": summary}
        with patch.object(server, "backend_get", return_value=response):
            _, page = await server.mcp.call_tool("get_transactions", dict(self.dates, plan_id=42))
            self.assertEqual(page["summary"], summary)

    async def test_tool_description_explains_totals(self):
        tools = await server.mcp.list_tools()
        description = next(tool.description for tool in tools if tool.name == "get_transactions")
        self.assertIn("transactionCount", description)
        for name in ("netInvestmentAmount", "currentMarketValue", "totalProfit",
                     "refReturnRate", "trueReturnRate"):
            self.assertIn(name, description)


if __name__ == "__main__":
    unittest.main()
