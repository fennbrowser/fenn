# Presentation publications

Firefox publishes bounded state for each native surface. ShellCore classifies
each publication before the presenter applies it. Firefox owns the browser
model and validates commands. Each channel keeps its own revision and, where
applicable, its own opening identity.

| Stream | Publication | Older revision |
| --- | --- | --- |
| Delta | A complete state with base zero or a change against the last accepted revision | Refused |
| Snapshot | Complete state | Ignored |
| Session | Complete state for the current opening | Ignored within that opening |

A revision must be nonzero. Only Delta streams accept a nonzero base. An
identical replay has no effect. A replay at the same revision with different
serialized content is a conflict. A newer delta with a nonzero base that
differs from the accepted revision has a gap. The consumer validates the
payload and leaves its accepted state unchanged on refusal. Session callers
check the opening before applying the stream rules.

When a channel supports delta recovery, the producer answers a refused update
with one independently validated complete publication. If the complete
publication fails, use the surface's failure handling. After an endpoint
reset, the producer sends complete state for the new endpoint.

An action has its own request identity. Where a surface stamps actions with a
structure revision or an opening, presentation changes such as a favicon
update can leave the action valid. Firefox still checks that the target,
context and command are current when the action reaches it. Send order can
express a dependency between channels on the same route, subject to snapshot
coalescing. Each route drains independently. A reference the consumer cannot
resolve cannot be used for an action. See [Message transport](message-transport.md)
for the ordering and coalescing rules.

## Testing

In a prepared source tree, run
`cargo test --manifest-path native/ShellCore/Cargo.toml --lib publication::tests`.
The tests cover replay, conflict, stale and gapped revisions, classification
without mutation, and reset. For a surface change, also exercise a refused
delta followed by complete state and verify that an action from a closed
opening has no effect.
