#pragma once

// Market: our view of the Run-3 market maker, fed by the `/trades` websocket.
//
// Lives on a SEPARATE websocket thread from `/update` (the trades callback in
// client_main.cc calls Ingest; the strategy thread reads via the snapshot
// accessors), so every field is mutex-guarded.
//
// Wire schema (confirmed from a live trainer /trades capture):
//   greeting:   {"message": "..."}                  -> reply {"game_id": id}
//   snapshot:   {"type":"snapshot","time_stamp":..,"books":[...]}  (rare; empty
//               at connect — the book is built from the events below)
//   order_add:  {"type":"order_add","order_id":N,"resource_id":R,
//                "side":"kBuy"|"kSell","quantity":Q,"price_per_unit":P,...}
//   order_remove: same shape; "reason":"requote" on MM refresh, etc.
//
// The book is therefore EVENT-DRIVEN: add inserts a resting order by order_id,
// remove deletes it. We keep all live orders keyed by order_id and derive best
// bid/ask on demand (only ~tens of live orders). The public feed does not tag
// ownership — we track our own resting orders via the /buy /sell HTTP response.

#include "base_types.h"

#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <spdlog/spdlog.h>
#include <string>
#include <unordered_map>

namespace miningbots::client {

// A resting order as reported to the strategy (price + remaining qty + its id).
struct Order {
  int price{0};
  int quantity{0};
  Id order_id{0};
};

class Market {
public:
  // Called from the /trades ws thread for every message. Returns true iff the
  // message was the server greeting — the caller then sends the subscription.
  bool Ingest(const std::string &raw) {
    SPDLOG_INFO("       received trades:{}", raw);

    nlohmann::json j;
    try {
      j = nlohmann::json::parse(raw);
    } catch (const std::exception &e) {
      SPDLOG_WARN("market: bad /trades json: {}", e.what());
      return false;
    }
    if (j.contains("message"))
      return true; // greeting -> caller subscribes

    std::lock_guard<std::mutex> lk(mu_);
    ++msg_count_;
    const std::string type = j.value("type", std::string{});

    if (type == "order_add") {
      if (auto o = ParseOrder(j))
        orders_[o->order_id] = *o;
    } else if (type == "order_remove") {
      if (j.contains("order_id"))
        orders_.erase((Id)j["order_id"].get<long long>());
    } else if (type == "snapshot") {
      // Full reset. The "books" array is empty at connect on the current server;
      // if a future server sends a populated snapshot, load it defensively.
      orders_.clear();
      ++refresh_count_;
      if (j.contains("books") && j["books"].is_array())
        for (const auto &b : j["books"])
          LoadBookEntry(b);
    } else if (j.contains("resources") && j["resources"].is_array()) {
      // Full-book SNAPSHOT feed: {"resources":[{resource_id,fair_price,bids:[..],
      // asks:[..]}]} with no "type" tag. The local mock and some servers push the
      // entire book every refresh instead of add/remove events. Reset and reload
      // so orders that vanished since the last push don't linger. Without this the
      // book stayed empty → BestAsk null → MarketOpen() never tripped → the bot
      // was stuck in RAMP and never traded.
      orders_.clear();
      ++refresh_count_;
      for (const auto &b : j["resources"])
        LoadBookEntry(b);
    }
    // fills/matches (if any) just adjust orders via the add/remove pair; our own
    // holdings come from /update cargo, so no special handling here.
    return false;
  }

  // ---- thread-safe snapshot accessors (strategy thread) ------------------

  bool SeenAnyMessage() const {
    std::lock_guard<std::mutex> lk(mu_);
    return msg_count_ > 0;
  }
  uint64_t RefreshCount() const {
    std::lock_guard<std::mutex> lk(mu_);
    return refresh_count_;
  }

  // Highest resting bid for `id`.
  std::optional<Order> BestBid(ResourceId id) const {
    std::lock_guard<std::mutex> lk(mu_);
    const BookOrder *best = nullptr;
    for (const auto &[oid, o] : orders_)
      if (o.rid == id && o.is_bid && (!best || o.price > best->price))
        best = &o;
    if (!best)
      return std::nullopt;
    return Order{best->price, best->quantity, best->order_id};
  }
  // Lowest resting ask for `id`.
  std::optional<Order> BestAsk(ResourceId id) const {
    std::lock_guard<std::mutex> lk(mu_);
    const BookOrder *best = nullptr;
    for (const auto &[oid, o] : orders_)
      if (o.rid == id && !o.is_bid && (!best || o.price < best->price))
        best = &o;
    if (!best)
      return std::nullopt;
    return Order{best->price, best->quantity, best->order_id};
  }
  // Midpoint of best bid/ask as a "fair" proxy (0 if a side is missing).
  int FairPrice(ResourceId id) const {
    auto b = BestBid(id);
    auto a = BestAsk(id);
    if (b && a)
      return (b->price + a->price) / 2;
    return 0;
  }
  // Total ask quantity resting at or below `max_price` — how many units a BUY at
  // `max_price` would fill immediately (the rest would rest as escrow). Sizes
  // buys to liquidity + the dump's "clear all asks".
  int AskQtyUpTo(ResourceId id, int max_price) const {
    std::lock_guard<std::mutex> lk(mu_);
    int q = 0;
    for (const auto &[oid, o] : orders_)
      if (o.rid == id && !o.is_bid && o.price <= max_price)
        q += o.quantity;
    return q;
  }

  // Total bid quantity resting at or above `min_price` — how many units a SELL at
  // `min_price` would fill immediately. Sizes sells to liquidity so nothing rests.
  int BidQtyDownTo(ResourceId id, int min_price) const {
    std::lock_guard<std::mutex> lk(mu_);
    int q = 0;
    for (const auto &[oid, o] : orders_)
      if (o.rid == id && o.is_bid && o.price >= min_price)
        q += o.quantity;
    return q;
  }

  // Is order `oid` still resting on the book? (false once filled/cancelled —
  // the feed order_removes it.) Lets us stop tracking a vanished order.
  bool HasOrder(Id oid) const {
    std::lock_guard<std::mutex> lk(mu_);
    return orders_.count(oid) > 0;
  }

private:
  struct BookOrder {
    ResourceId rid{0};
    bool is_bid{false};
    int price{0};
    int quantity{0};
    Id order_id{0};
  };

  static std::optional<BookOrder> ParseOrder(const nlohmann::json &j) {
    // Order id is "order_id" in the add/remove event feed, but "id" in the
    // full-book resources snapshot — accept either so both feed shapes load.
    const bool has_oid = j.contains("order_id") || j.contains("id");
    if (!has_oid || !j.contains("resource_id") || !j.contains("price_per_unit"))
      return std::nullopt;
    BookOrder o;
    o.order_id = (Id)(j.contains("order_id") ? j["order_id"].get<long long>()
                                             : j["id"].get<long long>());
    o.rid = (ResourceId)j["resource_id"].get<int>();
    o.price = j["price_per_unit"].get<int>();
    o.quantity = j.value("quantity", 0);
    const std::string side = j.value("side", std::string{});
    o.is_bid = (side == "kBuy");
    return o;
  }

  void LoadBookEntry(const nlohmann::json &b) {
    // Defensive loader for a populated snapshot entry. Tolerates either a flat
    // order list or per-resource bids/asks; unknown shapes are skipped.
    auto load_side = [&](const char *key, bool is_bid) {
      if (!b.contains(key) || !b[key].is_array())
        return;
      ResourceId rid = b.contains("resource_id")
                           ? (ResourceId)b["resource_id"].get<int>()
                           : 0;
      for (const auto &o : b[key]) {
        if (auto po = ParseOrder(o)) {
          po->is_bid = is_bid;
          if (po->rid == 0)
            po->rid = rid;
          orders_[po->order_id] = *po;
        }
      }
    };
    load_side("bids", true);
    load_side("asks", false);
  }

  mutable std::mutex mu_;
  uint64_t msg_count_{0};
  uint64_t refresh_count_{0};
  std::unordered_map<Id, BookOrder> orders_; // live resting orders by order_id
};

} // namespace miningbots::client
