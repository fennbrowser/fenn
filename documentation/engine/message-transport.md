# Message transport

EngineLink connects the Windows shell and Firefox engine through a local
named pipe. Windows limits the pipe to the current logon session and rejects
remote clients. The peers check process identity and exchange a protocol
version, matching ABI versions and the connection generation before
accepting application traffic. The Rust `shell-transport` crate defines
framing, sequencing, queue limits and reconnect descriptor parsing.

A frame has a fixed little-endian header and a bounded payload. The header
identifies its channel and kind, connection generation, window serial,
sequence, revision or request ID, and payload length. The codec checks the
channel, kind and payload before it passes the frame on. Each route has its
own window serial map. A serial is never reused on that route within the same
generation. A replacement gets a new generation. The receiver drops traffic
for an old generation or a retired window and closes the link on a sequence
error in the current generation.

| Delivery class | Behavior |
| --- | --- |
| Control | Returns credit outside the application queue |
| Snapshot | May replace an unsent frame for the same window, channel and kind within the trailing run of snapshots |
| Delta | Keeps order and reports overflow so the producer can recover with complete state |
| Ordered | Keeps order and reports overflow to the caller |

Within a route, ordered frames and deltas are barriers to snapshot
replacement. For example, a geometry update that hides an address surface
cannot replace the show queued before a dependent address publication.
Frame and byte credits bound traffic in flight. The main and page-input
pipe routes have independent queues and credits. Transport delivery and [publication acceptance](publications.md)
are separate steps. An acknowledgement of transport credit does not confirm
that Firefox executed a browser command.

## Testing

In a prepared source tree, run
`cargo test --manifest-path native/ShellCore/Cargo.toml -p shell-transport`.
The tests cover malformed records, route saturation, credit, recovery
descriptors, order across barriers and late traffic. For an integration
change, also exercise peer rejection and disconnection with a patched Windows
build, and verify that an invalid connection never becomes ready.
