---
name: nogps-pr
description: Finish a NoGPS change and open its pull request. Covers tests, living docs, both platforms, a review in a fresh context, and the PR description. Use when a change is ready for a PR.
argument-hint: "[issue number]"
---

# Finish a NoGPS change

0. **Server.** A change that is only in `server/` is finished there, not here: its flow is `server/CLAUDE.md`
   (`npm run format:check`, `lint`, `typecheck`, `npm test` for verification, `gh pr create -R koloboid/NoNGPS-Server
   --base main`, the same **Why**/**What**/**Tested** body). A change of its API (OpenAPI) changes the server and the
   app in step: two PRs that link each other.
1. **Scope.** `git fetch origin`, then review `git diff origin/master...HEAD` and `git status`. Commit only what
   belongs to this change. Local Xcode project noise and unrelated files stay out. If `origin/master` moved under
   the branch, tell the user before merging it in.
2. **Verify.** Follow "Verification" in `.claude/rules/nogps-workflow.md`. Paste the test command and its result.
   On Windows, say that CI runs the C++ tests. Don't claim tests passed if they didn't run.
3. **Living docs.** If a rule or constant of the core changed, update `docs/nogps/navigation-rules.md`. If the box
   protocol changed, update `docs/nogps/esp32-firmware-spec.md`. Put these in a separate `[docs]` commit.
4. **Both platforms and follow-ups.** A change that both apps show is made on iOS and Android in this PR; if one
   platform is missing, do it now unless the user says otherwise. Then open an issue for everything this change still
   leaves to do, as "Work you don't do now goes to an issue" in the rule says. That covers a platform part
   deliberately left out and a bug noticed on the way, not a check on a device: that goes in **Tested**. Generated
   strings go in their own `[strings] Regenerated` commit, as `CLAUDE.md` says.
5. **Review.** Run `/code-review medium` on the branch. It works in a fresh context; without a level it reuses the
   last one typed, which can be costly. Fix the correctness findings. Skip style preferences and defensive code for
   cases that can't happen.
6. **PR.** The repo is public. Show the title and body to the user, with the links of the issues from step 4, and
   create the PR only after they confirm. Push, then run `gh pr create --base master` with this body:
   - `Fixes #<issue>` when there is one;
   - **Why**: the problem and its evidence;
   - **What**: behavior changes, with names of constants and functions;
   - **Tested**: commands and results, and replay numbers before and after, for the
     "made from" days and for the held-out days apart (`nogps_replay.py days <logs>`); better on the first and not on
     the second means the rule fits its case only. Last, what was not checked on a device;
   - **Other platform**: the links of the issues from step 4, or "Nothing to do" and why. CI fails the PR without
     one of them. Add "Xcode project not verified" when that applies;
   - "Written with Claude Code."
7. **Reviewer.** None is requested: the PR doesn't wait for the other person.
