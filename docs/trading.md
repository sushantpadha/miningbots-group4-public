# What's New In Run 3

Run 3 adds a **market economy**. Granite becomes a currency, your factory bots can buy and sell resources, and there is a new penalty for hoarding. Your client should read all trading rules from `GET /trade_config` (just like you read the map rules from `/map_config`); do not hardcode prices, ladder sizes, the holding cap, or the tax curve.

## Granite Is Now Money

Granite (resource id `0`) is the **trading currency**. Every other resource can be bought and sold for granite. You cannot trade granite itself.

Prices are quoted in **granite per unit**. For example, if Vibranium's fair price is `7`, then buying 1 Vibranium costs around 7 granite and selling 1 Vibranium earns around 7 granite (the exact price depends on the order book — see below).

Only **factory bots** can trade. Granite, like every other resource, is held in a bot's cargo.

## The Market

The market for each resource is an order book with two sides:

- **Asks** (sell orders): someone offering a resource in exchange for granite.
- **Bids** (buy orders): someone offering granite in exchange for a resource.

Two kinds of participants post orders:

1. **The NPC market maker.** An infinitely-rich background trader. It is **silent for the first ~30 seconds** of the match, then posts a ladder of orders around each resource's *fair price* and refreshes that ladder every ~10 seconds. Its sell orders are priced a little above the fair price and its buy orders a little below; larger quantities sit at worse prices. Read the exact ladder shape from `/trade_config`.
2. **Other teams.** When your order is not fully filled, the remainder **rests** on the book for other teams to trade against (see below).

Fair prices **drift** over time: heavy net buying of a resource pushes its price up, heavy net selling pushes it down.

## Buying: `POST /buy`

```text
POST /buy?request=<ActionTradeRequest JSON>
```

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 1312536966,
  "resource_id": 1,
  "quantity": 30,
  "limit_price": 11
}
```

Your factory bot (`bot_id`) buys up to `quantity` units of `resource_id`, paying granite from its own cargo. `limit_price` is the **most granite per unit you are willing to pay**. The order fills against the cheapest available asks up to your limit; any unfilled remainder **rests as your buy order** at `limit_price`, with the granite for it reserved (escrowed) from your bot immediately.

## Selling: `POST /sell`

```text
POST /sell?request=<ActionTradeRequest JSON>
```

Same request shape as `/buy`. Your factory bot sells up to `quantity` units of `resource_id` from its cargo, receiving granite. `limit_price` is the **least granite per unit you are willing to accept**. It fills against the highest available bids down to your limit; any unfilled remainder rests as your sell order, with the resource for it escrowed from your bot.

### Trade response

A successful `/buy` or `/sell` returns an `ActionResponse` whose `job_id` field is the **id of your resting order** (the part that was not filled immediately), or `0` if your order filled completely. Keep this id if you want to cancel the resting order later.

Watch your factory bot's cargo on the `/update` websocket to see granite and resources change as fills happen.

### Common trade errors

| Error | Meaning |
| --- | --- |
| `kInvalidActionForThisBotVariant` | The `bot_id` is not a factory bot. |
| `kInvalidTradeResource` | You tried to trade granite (id 0), or used a non-positive quantity. |
| `kTradeLimitPriceNotMet` | `limit_price` must be positive. |
| `kNotEnoughResources` | The bot lacked the granite (to buy) or resource (to sell), so nothing happened. |

## Cancelling a resting order: `POST /cancel_order`

```text
POST /cancel_order?request=<ActionCancelTradeRequest JSON>
```

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "order_id": 4210
}
```

Cancels your resting order and **refunds its escrow** (the reserved granite for a buy, or the reserved resource for a sell) back to the owning factory bot. You can only cancel your own orders (`kNotYourOrder` otherwise; `kInvalidOrderId` if it no longer exists).

## Market data: the `/trades` WebSocket

Connect to the `/trades` websocket and send a subscribe message with the game id:

```json
{ "game_id": 1477870032 }
```

You then receive:

- A **market snapshot** immediately on subscribe and again on every NPC refresh. It lists, per resource, the current `fair_price` and the resting `bids` and `asks` (each order has `id`, `resource_id`, `side`, `quantity`, and `price_per_unit`).
- Public market events when orders are created, cancelled, and filled. Create/cancel events identify the public order, not the owning team. Fill events include `resource_id`, `side`, `quantity`, `price_per_unit`, and `time_stamp`. Use fill events to track where the price is moving.

The `/trades` feed is public market data: it never reveals which team owns an order.

## Trading rules: `GET /trade_config`

```text
GET /trade_config
```

Returns all trading balance values: the NPC start delay and refresh interval, the ladder shape (tiers, quantities, spread, price step), the price drift and clamp, the seed fair prices, and the holding-cap and tax numbers below. Read these from the server rather than hardcoding them.

## The Holding Tax (don't hoard!)

To reward trading, each team now has a **pre-tax holding cap**. Your **total holdings** — the sum of *every* resource amount, granite included, across *all* your bots, **plus everything escrowed in your resting orders** (the granite reserved by your open buys and the resources reserved by your open sells) — is compared against a cap that grows with your fleet:

```
cap = market_holding_cap_base + market_holding_cap_per_bot * (number of your non-factory bots)
```

If your total holdings exceed the cap, your bots' **energy regeneration is reduced**. For every `market_tax_step_pct` (e.g. 20%) you are over the cap, each bot regenerates `market_tax_energy_per_step` (e.g. 20) less energy per interval, down to **zero regeneration** once you reach `market_tax_max_pct` (e.g. 400%) over the cap. All four numbers come from `/trade_config`.

The cap is recalculated continuously, so:

- Building more **non-factory** bots raises your cap and eases the tax.
- Factory bots do **not** raise the cap (they are your traders and vaults), so a few factories holding a large stockpile will be taxed hard.
- Spending down — by building bots, crafting, or **selling resources for granite and then spending the granite** — brings you back under the cap. Note granite counts toward holdings too, so sitting on a granite pile is also taxed; put it to work.
- Parking inventory in resting `/buy` or `/sell` orders does **not** dodge the tax: escrowed granite and resources still count toward your holdings until the order fills or is cancelled. Only resources that leave your team entirely (spent, or sold to someone else) reduce the holdings total.

## Suggested Client Changes

- Add a `/trades` websocket client and keep a local view of the order book and fair prices.
- On `GET /trade_config`, load the cap and tax curve, and track your team's total holdings so you can stay under the cap (or accept the tax deliberately).
- Teach your factory bots to `/buy` resources you are short of and `/sell` surpluses, using `limit_price` to control how aggressively you cross the spread.
- Track the resting-order ids you get back so you can `/cancel_order` when the market moves.
