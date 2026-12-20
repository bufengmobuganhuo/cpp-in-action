# Stock Lab 远程 MCP 服务

本服务通过 Streamable HTTP 提供投资组合读取和新增交易记录工具，并为 ChatGPT 插件提供 OAuth 授权码 + PKCE 登录流程。新增记录前应由用户在客户端确认工具调用及请求字段。

## 运行配置

将 `.env.example` 复制到 `/etc/stock-lab-mcp/mcp.env`（或 systemd 服务引用的其他私有配置路径），并设置：

- `STOCK_LAB_MCP_PUBLIC_URL`：MCP 服务的公开 HTTPS 源地址，不带 `/mcp`。
- `STOCK_LAB_BACKEND_URL`：C++ 后端 API 的 HTTPS 源地址。
- `STOCK_LAB_AI_JWT_SECRET`：与 C++ 后端配置相同的随机密钥，至少 32 个字符。
- `STOCK_LAB_MCP_STATE_DB`：保存 OAuth 客户端注册信息的持久化本地路径。
- 生产环境设置 `STOCK_LAB_VERIFY_TLS=true`。

C++ 后端需要配置 `JWT_SECRET`、`STOCK_LAB_AI_JWT_SECRET` 和 `STOCK_LAB_MCP_AUDIENCE`。`STOCK_LAB_MCP_AUDIENCE` 必须与 `STOCK_LAB_MCP_PUBLIC_URL` 完全一致。不要将 JWT 密钥提交到 Git 或放入插件 ZIP。

OAuth 授权码和待处理的登录状态保存在进程内存中，因此 Uvicorn 只能运行一个 worker。OAuth 客户端注册信息保存在 SQLite 中。MCP 源码和 Python 虚拟环境应放在后端发布目录之外，例如 `/opt/stock-lab-mcp/current` 和 `/opt/stock-lab-mcp/venv`。服务不保存投资组合数据，也不缓存后端响应。

## 本地运行

```sh
python3 -m venv .venv
. .venv/bin/activate
pip install -r requirements.txt
uvicorn server:app --host 127.0.0.1 --port 8090
```

本地 HTTP 地址为 `http://127.0.0.1:8090/mcp`。ChatGPT 需要公开 HTTPS 地址，通常由 Nginx 反向代理到 MCP 服务。不要在公网直接暴露 HTTP 服务。

## OAuth 行为

服务会发布 MCP 受保护资源和 OAuth 授权服务器元数据，支持动态客户端注册，强制使用 PKCE S256，校验资源地址和受众，并且只重定向到已注册的 ChatGPT HTTPS Connector 地址。用户在 MCP 服务提供的授权页面输入邮箱及邮件验证码。随后服务使用登录 JWT 换取有效期 30 天、范围为 `portfolio:read portfolio:write` 的专用 JWT，并将其返回给 ChatGPT。该令牌仅允许读取投资组合和新增交易记录。登录 JWT 不会返回给 ChatGPT。

后端仅允许此类令牌访问投资组合读取路由及 `POST /api/transaction/record`。轮换 `STOCK_LAB_AI_JWT_SECRET` 会撤销所有已签发的AI 令牌。用户可以在 ChatGPT 中断开插件；如需立即全局撤销令牌，轮换此密钥并重启后端和 MCP 服务。

## 工具及返回字段

所有工具直接返回后端的 `data` 对象，不包含外层的 `code` / `msg` 包装。金额和数量以十进制字符串返回。

### `get_positions`

返回 `totalNetInvestmentAmount`、`totalFloatingProfit`、`cumulativeProfit` 和 `positionDetails`。前两个汇总值只统计能获取最新报价的当前持仓；`cumulativeProfit` 包含当前持仓和已清仓快照的盈亏。每个 `positionDetails` 项表示一个当前持有的标的，包含 `id`、`symbol`、`description`、`dilutedCost`、`positionQuantity`、`netInvestmentAmount`、`commission`、`ratio`、`latestPrice`、`totalProfit`、`cumulativeProfit`、`refReturnRate`、`trueReturnRate`、`createdAt` 和 `updatedAt`。`ratio` 是比例值，回报率字段是百分比。`totalProfit` 是后端计算的当前持仓盈亏；明细中的 `cumulativeProfit` 包含该标的已清仓部分的盈亏。无法获取报价时，该持仓会从 `positionDetails` 和依赖报价的汇总值中省略。

### `get_transaction_plans`

参数：`page_num`（从 1 开始，默认 1）和 `page_size`（1 到 100，默认 50）。返回 `pageNum`、`pageSize`、`total` 和 `data`。每个计划包含 `id`、`symbol`、可选的 `amount`、`frequency`（`DAILY`、`WEEKLY`、`MONTHLY`）、`frequencyDesc`、按需提供的 `weekDay` / `weekOrder`、`remindTime`（`HH:mm`）、`startDate`（`YYYY-MM-DD`）、`nextExecuteTime`（本地时间戳）和布尔值 `enabled`。`total` 是当前用户可见的计划总数。

### `get_transactions`

传入包含首尾日期的 `start_date` 和 `end_date`（格式为 `YYYY-MM-DD`），可选参数有 `plan_id`、`symbol`、`page_size`（1 到 100）和 `last_id`。返回 `pageNum`、`pageSize`、`total`、`data`、`summary`、`nextLastId` 和 `hasMore`。每条记录包含 `id`、`symbol`、`filledDateTime`（本地时间戳）、`filledQty`、`filledPrice`、`action`（`BUY` / `SELL`）、`filledAmount`、`commission`、`planId` 和 `remark`。结果按 ID 降序排列。`total` 是符合筛选条件且 ID 小于本次 `last_id` 的记录数，含当前页。需要更多明细且 `hasMore` 为 `true` 时，将 `nextLastId` 用作下一次请求的 `last_id`。

`summary` 覆盖符合日期和标的或计划筛选条件的全部交易，与游标和每页条数无关。只需汇总时，传 `page_size=1` 查询一次即可。翻页时不能累加各页汇总。旧后端可能省略此字段，缺失时不能当作零。

| 字段 | 含义 |
| --- | --- |
| `transactionCount` | 区间交易笔数，整数 |
| `totalBuyAmount`、`totalSellAmount` | 买入、卖出成交金额 |
| `totalBuyQty`、`totalSellQty` | 买入、卖出数量 |
| `netQty` | 买入数量减卖出数量 |
| `commission` | 买卖佣金合计 |
| `netInvestmentAmount` | 买入金额减卖出金额再加佣金 |
| `currentMarketValue` | 各标的区间净买入数量乘最新价，再求和。净卖出时可能为负 |
| `totalProfit` | 上述市值减去净投入金额 |
| `refReturnRate` | 损益除以买入金额的百分比 |
| `trueReturnRate` | 损益除以净投入金额的百分比 |

损益仅对筛选出的交易按最新价估值，不代表历史区间账户收益或已实现盈亏。收益率字符串 `1.25000` 表示 1.25%。分母非正时对应收益率为 `null`。缺少必要行情时四个字段均为 `null`。旧版本可能省略这些字段，空值和缺失值均不能当作零。

`symbol` 按完整标的代码匹配（不区分大小写，例如 `goog` 匹配 `GOOG`）；空值视为未筛选。不能同时传入非空的 `symbol` 和 `plan_id`。翻页时保持日期和筛选条件不变。

### `get_plan_statistics`

参数：`plan_id`。返回 `totalInvestTimes`（未删除的交易记录数量）、`totalInvestAmount`（成交金额总和）、`totalInvestQty`（成交数量总和）、`totalInvestCommission`（佣金总和）和 `nextTargetValue`（计划单次金额 ×（记录数 + 1））。统计包含 `BUY` 和 `SELL` 记录。

ChatGPT 使用的详细工具指引见随插件打包的 `skills/stock-lab-portfolio/SKILL.md`。

## 更新服务器上的 MCP 服务

MCP 服务应部署在后端发布目录之外。以下示例假设服务器路径为 `/opt/stock-lab-mcp/current`，systemd 服务名为 `stock-lab-mcp`，环境配置位于 `/etc/stock-lab-mcp/mcp.env`。部署时不要覆盖环境配置、虚拟环境或 OAuth SQLite 状态库。

先在本地仓库根目录同步 MCP 源码：

```sh
rsync -avz --delete \
  --exclude='.env' \
  --exclude='stock-lab-mcp-state.sqlite3' \
  -e 'ssh -i your-key.pem' \
  mcp/stock_lab_mcp/ \
  ec2-user@your-server:/opt/stock-lab-mcp/current/
```

然后登录服务器，安装依赖并重启服务：

```sh
ssh -i your-key.pem ec2-user@your-server
source /opt/stock-lab-mcp/venv/bin/activate
pip install -r /opt/stock-lab-mcp/current/requirements.txt
sudo systemctl restart stock-lab-mcp
sudo systemctl status stock-lab-mcp --no-pager
sudo journalctl -u stock-lab-mcp -n 100 --no-pager
```

确认 Nginx 已将 MCP HTTPS 路由代理到 `127.0.0.1:8090` 后，再检查 HTTPS 服务健康状态：

```sh
curl -fsS https://your-domain.example/healthz
```

`server.py` 中的工具描述会在 MCP 服务重启后更新。Skill 说明单独打包在插件 ZIP 中，更新 Skill 后还要重新生成并在 ChatGPT 中上传 ZIP。

## 生成并上传插件 ZIP

在仓库根目录执行：

```sh
python3 plugins/stock-lab/package_plugin.py \
  --mcp-url https://your-domain.example/mcp \
  --output /tmp/stock-lab-portfolio.zip
```

将生成的 ZIP 上传到 ChatGPT 插件界面。ZIP 只包含 manifest、MCP endpoint 配置和 Skill 指引，不包含后端代码或密钥。重新上传后，在 ChatGPT 中重新连接或刷新插件工具，使新 Skill 和工具描述生效。

### `add_transaction`

提交一条买入或卖出交易，字段映射到后端交易记录 DTO。客户端应在调用前展示并让用户确认完整工具参数；卖出记录还会经过后端持仓数量校验。参数包括 `symbol`、`action`、`filled_price`、`filled_qty`、可选的 `commission`、`filled_date_time`、`plan_id` 和 `remark`。时间格式为 `YYYY-MM-DD HH:MM:SS`，备注最多 300 个字符。写入后后端在同一事务中更新持仓快照。
