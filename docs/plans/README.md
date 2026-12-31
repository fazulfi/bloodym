# Build queue

Plans saved under `docs/plans/`. Each plan has a matching `-megaprompt.md` that a build agent executes. The fork has GitHub issues disabled, so this file is the queue.

| Order | Plan | Megaprompt | Status | Branch | Notes |
|-------|------|------------|--------|--------|-------|
| 1 | [windows-port-v1.md](windows-port-v1.md) | [windows-port-v1-megaprompt.md](windows-port-v1-megaprompt.md) | done | `windows-v1` | CI green, installed locally; PR #23 / issue #31 updated |
| 2 | [scroll-smoothness-v1.md](scroll-smoothness-v1.md) | [scroll-smoothness-v1-megaprompt.md](scroll-smoothness-v1-megaprompt.md) | queued | `feat/smooth-scroll` (after merging upstream `main` into `windows-v1`) | Audit + user decisions locked; ready for build agent |

## Queue rules

- A plan is `queued` once audited against the code and all user decisions are locked; it becomes `active` when a build agent starts it and `done` when its verification commands pass and evidence is attached to the PR.
- Do not start a plan whose base branch has not been synced with upstream `gusquadri/bloodym` `main`.
- Update this table in the same PR that ships a plan.
