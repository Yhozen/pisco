---
name: learn-alchemy
description: Learn how Alchemy 2 turns cloud/'s Effect program into a planned Cloudflare deployment, and how to read a plan of the Pisco stack without changing anything. Use before touching apps/infra/alchemy.run.ts, a binding, a stage, or the state store.
---

# Learn Alchemy (the Pisco stack)

Alchemy 2 declares cloud resources in an Effect program. One program declares the resources, their bindings, where
the deployment's state lives, and the Worker that uses them. Alchemy compares that program with the stored state and
shows a plan before it changes anything.

Sam Goodwin's shorthand for Alchemy is "if it compiles, it should deploy and run." Use the compiler for feedback, and
read the plan for what the cloud will do. Typechecking cannot prove that a binding exists in the account.

## The vocabulary

- **Stack**: one infrastructure program and its outputs. `Alchemy.Stack("Pisco", ...)` in `apps/infra/alchemy.run.ts`.
- **Provider**: the cloud API's implementation. `Cloudflare.providers()` in the Stack's options.
- **State**: what a Stack already owns. Pisco keeps it in its own store, the Worker `alchemy-state-store-pisco`
  (`Cloudflare.state({ workerName: "alchemy-state-store-pisco" })`), never the account's shared `alchemy-state-store`.
- **Resource**: a declared cloud object with a stable logical name: `Files` (the R2 bucket), `Site` (the Worker).
- **Binding**: a runtime value attached to a Worker. `env: { BUCKET: files }` makes `env.BUCKET` an R2 bucket in
  `apps/site/src/worker.ts`; `assets` adds `env.ASSETS`.
- **Plan**: the difference between the program and the stored state: `create`, `update`, `replace`, `delete`, `noop`.
- **Stage**: one isolated deployment of the Stack. `prod` is `pisco.rccpr.tech`; any other stage gets
  `pisco-<stage>-…` names and a workers.dev URL, no domain.

## Trace the stack

Read `apps/infra/alchemy.run.ts` from top to bottom.

1. The state layer: the `alchemy-state-store-pisco` Worker, bootstrapped by the owner's side and Pisco's alone. The
   placeholder stack `PiscoPlaceholder` (the Worker `pisco-soon`) keeps its state there too; it is not this Stack's.
2. `yield* Alchemy.Stack` gives the stage. `prod` names resources `pisco-…`; another stage `pisco-<stage>-…`.
3. `Cloudflare.R2.Bucket("Files", { name })`: the apps' files. Its objects are put by `apps/site/scripts/put.ts`,
   never by the Stack.
4. `Cloudflare.Worker("Site", ...)`: `main` is `apps/site/src/worker.ts`, bundled by Alchemy; `assets` is
   `apps/site/public` with `runWorkerFirst: true`, so every request goes through the Worker and gets the same
   headers; `compatibility.date` comes from `apps/site/src/compatibility.ts`, the same date the tests run.
5. In `prod`, `domain: "pisco.rccpr.tech"` and no workers.dev URL. The zone `rccpr.tech` exists and is not this
   Stack's: Alchemy looks it up by name and attaches a custom domain.

## Plan, never apply

Agents do not deploy, apply or destroy anything in this account: the owner does (`cloud/AGENTS.md`). The account
holds the owner's other projects. A plan reads the stored state and the account and changes nothing:

```sh
CI=true pnpm infra:plan --stage prod
```

`CI=true` matters: without it, Alchemy deploys a missing state store, or upgrades an outdated one, as part of a plan
(`deployMissing` and `upgradeOutdated` in `alchemy/src/State/Provisioning.ts`). With it, both stop with an error.

Read every line of a plan. Stop and report if it shows a resource that is not `pisco-…`, a `delete` or a `replace`
nobody asked for, or a stage other than the one named.

## Gotchas found here

- `Cloudflare.state()` with no name is the account's shared `alchemy-state-store`. Alchemy 2.0.0-beta.88 expects
  store version 9 and upgrades an older store in place, which can break the other stacks that use it. Keep
  `workerName: "alchemy-state-store-pisco"`.
- Credentials: `CLOUDFLARE_API_TOKEN` and `CLOUDFLARE_ACCOUNT_ID` in the environment win over any Alchemy profile.
  Never print them.
- The compatibility date must be one the local workerd (miniflare's) supports, or the tests cannot start the
  Worker: `2026-08-01` with miniflare 4.20260730.0.
- A Worker always sees `Accept-Encoding: br, gzip`: Cloudflare's edge rewrites it. The client's own header is
  `request.cf.clientAcceptEncoding` (miniflare imitates both).
- Alchemy is a beta pinned exactly (`pnpm-workspace.yaml`'s catalog). Read its source in `node_modules/alchemy/src`
  and `node_modules/@alchemy.run/cloudflare/src` before copying an example from elsewhere.

## Read before changing

1. `cloud/AGENTS.md` for the rules, the commands and what agents may not do.
2. `apps/infra/alchemy.run.ts` for the Stack.
3. `apps/site/src/worker.ts` for the bindings it reads.
4. `.agents/skills/UPSTREAM.md` for where this skill came from.

Name the resource, ask for a plan, and read the diff.
