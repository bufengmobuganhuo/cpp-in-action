#!/usr/bin/env python3
"""Build a ChatGPT plugin ZIP after the MCP HTTPS endpoint is deployed."""

from __future__ import annotations

import argparse
import json
import re
import zipfile
from pathlib import Path


ROOT = Path(__file__).resolve().parent


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--mcp-url", required=True, help="Public HTTPS MCP endpoint, e.g. https://mcp.example.com/mcp")
    parser.add_argument("--output", default="stock-lab-portfolio.zip")
    args = parser.parse_args()

    if not args.mcp_url.startswith("https://") or not args.mcp_url.endswith("/mcp"):
        parser.error("--mcp-url must be an HTTPS URL ending in /mcp")
    mcp_config = (ROOT / "mcp.json.template").read_text(encoding="utf-8")
    mcp_config = mcp_config.replace("__STOCK_LAB_MCP_URL__", args.mcp_url)
    json.loads(mcp_config)

    output = Path(args.output).expanduser().resolve()
    with zipfile.ZipFile(output, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        archive.write(ROOT / "plugin.json", "plugin.json")
        archive.writestr("mcp.json", mcp_config)
        for path in sorted((ROOT / "skills").rglob("*")):
            if path.is_file():
                archive.write(path, path.relative_to(ROOT).as_posix())
    print(output)


if __name__ == "__main__":
    main()
