# Wire Protocol v1

The binary order-entry protocol spoken between clients and the exchange server.

## General

- **Transport:** TCP. Each connection is one client session.
- **Byte order:** little-endian for every integer field.
- **Prices:** `u64` in integer ticks. No floats anywhere.
- **Orders:** limit orders only, resting until cancelled. No market or IOC
  orders in v1.
- **Reserved bytes:** senders must write them as zero; receivers ignore them.
  They exist so later versions can add fields without moving existing ones.
- **Timestamps:** none on the wire. The server timestamps each order when it
  arrives, which preserves the engine's non-decreasing-time invariant.

## Frame header (4 bytes)

| Offset | Field     | Type  | Notes                                               |
|--------|-----------|-------|-----------------------------------------------------|
| 0      | `length`  | `u16` | Total frame size in bytes, **including** this header |
| 2      | `type`    | `u8`  | See message types                                   |
| 3      | `version` | `u8`  | Must be `1`                                         |

**Framing rules.** Breaking any of these means the stream can no longer be
trusted, so the server **closes the connection** and sends no `Reject`:

- `version != 1`
- `type` is unknown, or it's a server → client type arriving from a client
- `length` isn't exactly the frame size listed for that `type`

Because every type has exactly one size, the exact-length rule also bounds the
largest frame; v1 needs no separate maximum.

## Message types

The top bit of `type` gives the direction: `0x0_` is client → server, `0x8_` is
server → client.

| Type   | Name     | Direction | Body size | Frame size |
|--------|----------|-----------|-----------|------------|
| `0x01` | NewOrder | C → S     | 40        | 44         |
| `0x02` | Cancel   | C → S     | 16        | 20         |
| `0x81` | Ack      | S → C     | 16        | 20         |
| `0x82` | Reject   | S → C     | 16        | 20         |
| `0x83` | Fill     | S → C     | 24        | 28         |

Body offsets below are measured from the **start of the body**, which
immediately follows the header. Frame offset = body offset + 4. Each body
lists its `u64` fields first and is a multiple of 8 bytes, so a C++ struct with
the same fields has no implicit padding and `sizeof` equals the body size.

### NewOrder `0x01` (body 40)

| Offset | Field           | Type      | Notes                                                    |
|--------|-----------------|-----------|----------------------------------------------------------|
| 0      | `clientOrderId` | `u64`     | Chosen by the client; echoed back in `Ack` / `Reject`    |
| 8      | `symbol`        | `char[8]` | ASCII, zero-padded; all 8 characters may be used, with no terminator. Must be non-empty, and every byte after the first `\0` must be `\0` |
| 16     | `price`         | `u64`     | Ticks, must be > 0                                       |
| 24     | `quantity`      | `u64`     | Must be > 0                                              |
| 32     | `side`          | `u8`      | `0` = buy, `1` = sell                                    |
| 33     | reserved        | `u8[7]`   |                                                          |

### Cancel `0x02` (body 16)

| Offset | Field           | Type  | Notes                                                        |
|--------|-----------------|-------|--------------------------------------------------------------|
| 0      | `clientOrderId` | `u64` | A new id for **this request**, so a `Reject` can be matched to it |
| 8      | `orderId`       | `u64` | Exchange id of the order to cancel, as given in its `Ack`    |

### Ack `0x81` (body 16)

| Offset | Field           | Type  | Notes                                                        |
|--------|-----------------|-------|--------------------------------------------------------------|
| 0      | `clientOrderId` | `u64` | The id from the request being acknowledged                   |
| 8      | `orderId`       | `u64` | For NewOrder: the newly assigned exchange id. For Cancel: the id of the cancelled order |

### Reject `0x82` (body 16)

| Offset | Field           | Type    | Notes                          |
|--------|-----------------|---------|--------------------------------|
| 0      | `clientOrderId` | `u64`   | The id from the rejected request |
| 8      | `reason`        | `u8`    | See reject reasons             |
| 9      | reserved        | `u8[7]` |                                |

### Fill `0x83` (body 24)

| Offset | Field      | Type  | Notes                              |
|--------|------------|-------|------------------------------------|
| 0      | `orderId`  | `u64` | The recipient's own order          |
| 8      | `price`    | `u64` | Execution price in ticks           |
| 16     | `quantity` | `u64` | Quantity filled in this execution  |

## Reject reasons

These are for frames that are well-formed but invalid, so the connection stays
open.

| Code | Name              | When                                                        |
|------|-------------------|-------------------------------------------------------------|
| 1    | `UnknownSymbol`   | `symbol` is well-formed but doesn't resolve to a book       |
| 2    | `InvalidSymbol`   | `symbol` is malformed: empty, or a non-`\0` byte after the first `\0` |
| 3    | `InvalidSide`     | `side` isn't 0 or 1                                         |
| 4    | `InvalidQuantity` | `quantity == 0`                                             |
| 5    | `InvalidPrice`    | `price == 0`                                                |
| 6    | `OrderNotFound`   | Cancel names an order that isn't resting (already filled, already cancelled, or never existed) |
| 7    | `NotOwner`        | Cancel names an order belonging to another session          |

`0` is deliberately unused, so a zeroed buffer can never look like a valid
reason.

`InvalidSymbol` is a client bug (bad bytes); `UnknownSymbol` is a valid ticker
the exchange doesn't list. Symbol characters are not otherwise restricted in
v1: any non-`\0` byte is accepted before the terminator.

**Check order.** A NewOrder with several problems gets exactly one reason, the
first failure in this order:

1. `InvalidSymbol`
2. `InvalidSide`
3. `InvalidQuantity`
4. `InvalidPrice`
5. `UnknownSymbol`, checked only once all of the above pass, because it needs
   the exchange's book list rather than the message alone.

For the first four this is reason-code order. `UnknownSymbol` is the
exception: it has the lowest code but is checked last.

## Behaviour

- **One engine fill becomes two `Fill` messages**, one to each side's session,
  each carrying that side's own `orderId` (the engine's `Fill` carries both
  `resting_order_id` and `aggressor_order_id`).
- **Order of replies:** a NewOrder's `Ack` is always sent before any `Fill` for
  that order. `addOrder` returns the aggressor's fills in the same call that
  rests the order, and the client can't interpret a `Fill` until it knows the
  `orderId`.
- **Ownership:** the server remembers which session created each order. A
  Cancel for an order from another session is rejected with `NotOwner`. The
  same `OrderId → session` map routes resting-side fills.
- **Uniqueness of `clientOrderId`** within a session is the client's
  responsibility and isn't enforced in v1.

## Deliberately left out of v1

- **Upper limits on price and quantity** (price bands, maximum order size).
  v1 only rejects zero.

- **`leavesQuantity` in `Fill`.** The engine doesn't report remaining
  quantity; clients can compute it from their order quantity and the fills
  received.
- **Login, heartbeats, sequence numbers.** TCP already guarantees ordering
  within one connection; these become worth adding once sessions need to
  outlive a single connection.
- **`Modify`.** The engine implements modify as remove plus re-add, so clients
  can send a Cancel followed by a NewOrder.
- **Time-in-force (e.g. IOC).** NewOrder's reserved bytes leave room for it
  without changing the frame size.

## Future: cache-line-sized frames

If kernel bypass is explored later, frames can be grown to 64 bytes (an 8-byte
header plus bodies padded to 56) as `version = 2`. Measure first: frames are
only cache-line aligned in memory if the receive buffer layout is controlled,
which packet headers and TCP segmentation usually prevent.
