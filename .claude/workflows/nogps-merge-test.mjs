// The scheduler of the merge train (nogps-merge.js), run with stubbed agents: the prep of the parallel set has to
// overlap, the merge gate has to stay one PR at a time, a PR whose master moved has to come back for one more round
// but not for ever, and every PR has to end up in the report. No dependencies: node .claude/workflows/nogps-merge-test.mjs
import { readFileSync } from 'node:fs'
import { fileURLToPath } from 'node:url'
import { dirname, join } from 'node:path'

const SCRIPT = process.argv[2] || join(dirname(fileURLToPath(import.meta.url)), 'nogps-merge.js')
// The workflow runtime gives the script its globals and wraps it, so it ends in a top-level return: wrap it the
// same way here, with stubs in place of the globals.
const SRC = readFileSync(SCRIPT, 'utf8').replace('export const meta', 'const meta')

const sleep = (ms) => new Promise((r) => setTimeout(r, ms))

async function runScript({ args, reply, quiet = true }) {
  const live = new Map() // label prefix -> current count
  const peak = new Map()
  const order = []
  const bump = (k, d) => {
    const n = (live.get(k) || 0) + d
    live.set(k, n)
    if (d > 0) peak.set(k, Math.max(peak.get(k) || 0, n))
  }
  let calls = 0
  const agent = async (prompt, opts = {}) => {
    const label = opts.label || '?'
    const kind = label.split(':')[0]
    calls++
    if (calls > 500) throw new Error('runaway: more than 500 agent calls')
    bump(kind, 1)
    order.push(`+${label}`)
    try {
      await sleep(1 + Math.floor(Math.random() * 4))
      return reply(label, opts, prompt)
    } finally {
      bump(kind, -1)
      order.push(`-${label}`)
    }
  }
  const logs = []
  const ctx = {
    args,
    agent,
    parallel: (fns) => Promise.all(fns.map((f) => f())),
    phase: () => {},
    log: (m) => {
      logs.push(m)
      if (!quiet) console.log('   log:', m)
    },
  }
  const keys = Object.keys(ctx)
  const fn = new Function(...keys, `return (async () => { ${SRC} })()`)
  const out = await fn(...keys.map((k) => ctx[k]))
  return { out, peak: Object.fromEntries(peak), order, logs, calls }
}

// The prep steps of one PR: whichever of them a worker is in, it holds that PR's slot.
const prepPeak = (peak) =>
  Math.max(peak.disk || 0, peak.update || 0, peak.review || 0, peak.confirm || 0, peak.fix || 0)

const pr = (n, extra = {}) => ({ number: n, title: `PR ${n}`, branch: `feature/p${n}`, head: `h${n}`, url: `u${n}`, ...extra })

let failures = 0
function check(name, cond, info) {
  if (cond) console.log(`  ok   ${name}`)
  else {
    console.log(`  FAIL ${name}`, info === undefined ? '' : JSON.stringify(info))
    failures++
  }
}

const base = (label) => {
  if (label === 'setup') return { ok: true, freeGb: 100 }
  if (label.startsWith('disk')) return { freeGb: 100 }
  if (label.startsWith('update')) return { status: 'ok', head: 'nh', prepMaster: 'm0' }
  if (label.startsWith('review')) return { findings: [] }
  if (label.startsWith('confirm')) return { findings: [] }
  if (label.startsWith('fix')) return { status: 'pushed', fixed: 1, rejected: 0, head: 'fh' }
  if (label.startsWith('merge')) return { status: 'merged', mergeCommit: 'c' + label.slice(7) }
  if (label === 'clean') return 'cleaned'
  throw new Error('unexpected label ' + label)
}

// --- 1. parallel prep, serial gate ---
{
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1), pr(2), pr(3), pr(4)], slots: 2 },
    reply: base,
  })
  console.log('1. four independent PRs, 2 slots')
  check('all four merged', r.out.merged === 4, r.out.results.map((x) => [x.pr, x.outcome]))
  check('every result is in the parallel set', r.out.results.every((x) => x.set === 'parallel'))
  check('two preps ran at once', prepPeak(r.peak) === 2, r.peak)
  check('the gate never ran twice at once', (r.peak.merge || 0) === 1, r.peak)
  check('one setup and one clean', r.order.filter((o) => o === '+setup').length === 1 && r.order.filter((o) => o === '+clean').length === 1)
}

// --- 2. gate seriality really excludes, measured across awaits ---
{
  let gateLive = 0
  let maxGate = 0
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1), pr(2), pr(3), pr(4), pr(5)], slots: 4 },
    // The gate's reply has to span an await: counted up and down in one synchronous reply, gateLive is back to 0
    // before any other worker can run, and the count would be 1 even with the gate's lock taken out.
    reply: async (label) => {
      if (label.startsWith('merge')) {
        gateLive++
        await sleep(4)
        maxGate = Math.max(maxGate, gateLive)
        gateLive--
      }
      return base(label)
    },
  })
  console.log('2. five PRs, 4 slots')
  check('all merged', r.out.merged === 5)
  check('gate strictly one at a time', maxGate === 1, { maxGate })
  check('four preps at once', prepPeak(r.peak) === 4, r.peak)
}

// --- 3. stale once, then merged ---
{
  const seen = {}
  const updates = []
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1), pr(2)], slots: 2, rounds: 3 },
    reply: (label, opts, prompt) => {
      if (label.startsWith('update')) updates.push(prompt)
      if (label.startsWith('merge')) {
        const n = label.slice(7)
        seen[n] = (seen[n] || 0) + 1
        if (n === '1' && seen[n] === 1) return { status: 'stale', staleFiles: ['libs/map/nogps/engine.cpp'] }
      }
      return base(label)
    },
  })
  console.log('3. one PR goes back for a stale master')
  check('both merged in the end', r.out.merged === 2, r.out.results.map((x) => [x.pr, x.outcome]))
  const one = r.out.results.find((x) => x.pr === 1)
  check('the extra round is counted', one.rounds === 2, one)
  check('staleRounds recorded', one.staleRounds === 1, one)
  check('#1 went through the gate twice', seen['1'] === 2, seen)
  check('#1 was updated twice', r.order.filter((o) => o === '+update:#1').length === 2)
  // The second prep of #1 can land in the other slot, whose worktree still has train/1 checked out.
  check(
    'the prep checks out past another worktree holding the branch',
    updates.every((p) => /checkout --force --ignore-other-worktrees -B train\/\d/.test(p)),
    updates.length,
  )
}

// --- 4. stale for ever: bounded by rounds ---
{
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1)], slots: 2, rounds: 2 },
    reply: (label) => (label.startsWith('merge') ? { status: 'stale', staleFiles: ['a.cpp'] } : base(label)),
  })
  console.log('4. master keeps moving under the PR')
  check('left open, not looping', r.out.merged === 0 && r.out.results[0].outcome === 'open', r.out.results)
  check('stopped at the round limit', r.out.results[0].rounds === 2, r.out.results[0])
  check('the reason names the rounds', /rounds are used up/.test(r.out.results[0].reason), r.out.results[0].reason)
}

// --- 5. findings that never clear ---
{
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1)], slots: 1, rounds: 2 },
    reply: (label) =>
      label.startsWith('review')
        ? { findings: [{ file: 'a.cpp', summary: 's', scenario: 'x' }] }
        : label.startsWith('fix')
          ? { status: 'pushed', fixed: 1, rejected: 1, head: 'h' }
          : base(label),
  })
  console.log('5. findings survive every round')
  check('open after the rounds', r.out.results[0].outcome === 'open' && r.out.results[0].rounds === 2, r.out.results[0])
  check('never reached the gate', !r.order.some((o) => o.startsWith('+merge')), r.order.filter((o) => o[0] === '+'))
}

// --- 6. the serial set runs after the parallel one, one at a time ---
{
  let maxAny = 0
  let live = 0
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1), pr(2)], serial: [pr(3), pr(4)], slots: 2 },
    reply: (label) => base(label),
  })
  console.log('6. a parallel set and a serial set')
  check('all four merged', r.out.merged === 4, r.out.results.map((x) => [x.pr, x.outcome, x.set]))
  const sets = Object.fromEntries(r.out.results.map((x) => [x.pr, x.set]))
  check('the sets are reported', sets[1] === 'parallel' && sets[3] === 'serial', sets)
  const firstSerial = r.order.indexOf('+update:#3')
  const lastParallelMerge = Math.max(r.order.lastIndexOf('+merge:#1'), r.order.lastIndexOf('+merge:#2'))
  check('the serial set starts after the parallel merges', firstSerial > lastParallelMerge, { firstSerial, lastParallelMerge })
  const s3 = r.order.indexOf('+update:#3')
  const s4 = r.order.indexOf('+update:#4')
  const m3 = r.order.indexOf('+merge:#3')
  check('#4 starts only after #3 is merged', s4 > m3 && m3 > s3, { s3, m3, s4 })
}

// --- 7. args.queue, the old single queue, still works ---
{
  const r = await runScript({ args: { ws: '/ws', queue: [pr(1), pr(2)] }, reply: base })
  console.log('7. the old args.queue')
  check('both merged, one at a time', r.out.merged === 2 && prepPeak(r.peak) === 1, r.peak)
  check('counted as the serial set', r.out.results.every((x) => x.set === 'serial'))
  check('no prep slot was asked for', r.out.slots === 0, r.out.slots)
}

// --- 8. a PR in both sets is taken once ---
{
  const r = await runScript({ args: { ws: '/ws', parallel: [pr(1)], serial: [pr(1), pr(2)], slots: 2 }, reply: base })
  console.log('8. the same PR in both sets')
  check('merged once', r.out.results.filter((x) => x.pr === 1).length === 1, r.out.results)
  check('the other one still runs', r.out.merged === 2)
}

// --- 9. the disk fills up ---
{
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1), pr(2), pr(3)], slots: 2 },
    reply: (label) => (label.startsWith('disk') ? { freeGb: 3 } : label === 'setup' ? { ok: true, freeGb: 3 } : base(label)),
  })
  console.log('9. under MIN_FREE_GB')
  check('nothing prepped', r.out.merged === 0 && !r.order.some((o) => o.startsWith('+update')), r.order.filter((o) => o[0] === '+'))
  check('every PR is in the report', r.out.results.length === 3, r.out.results.map((x) => [x.pr, x.reason]))
  check('the disk is named', r.out.results.every((x) => /GB free|disk filled up/.test(x.reason)), r.out.results.map((x) => x.reason))
  check('it still cleaned up', r.order.includes('+clean'))
}

// --- 10. the update fails / the branch moved ---
{
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1), pr(2)], slots: 2 },
    reply: (label) =>
      label === 'update:#1' ? { status: 'moved', reason: 'somebody pushed to it' } : base(label),
  })
  console.log('10. a branch that moved under the train')
  const one = r.out.results.find((x) => x.pr === 1)
  check('#1 left open with the reason', one.outcome === 'open' && one.reason === 'somebody pushed to it', one)
  check('#1 never reached the gate', !r.order.includes('+merge:#1'))
  check('#2 still merged', r.out.results.find((x) => x.pr === 2).outcome === 'merged')
}

// --- 11. an agent that stops, and a thrown error ---
{
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1), pr(2)], slots: 2 },
    reply: (label) => {
      if (label === 'review:#1/1') return null
      if (label === 'merge:#2') throw new Error('boom')
      return base(label)
    },
  })
  console.log('11. an agent stops, another throws')
  check('#1 open: the review agent stopped', r.out.results.find((x) => x.pr === 1).reason === 'the review agent stopped', r.out.results)
  check('#2 open with the error', /boom/.test(r.out.results.find((x) => x.pr === 2).reason), r.out.results)
  check('the run still finished and cleaned', r.order.includes('+clean'))
}

// --- 12. setup refuses ---
{
  let err = null
  try {
    await runScript({ args: { ws: '/ws', parallel: [pr(1)] }, reply: (label) => (label === 'setup' ? { ok: false, reason: 'merge-1 is dirty', freeGb: 50 } : base(label)) })
  } catch (e) {
    err = e
  }
  console.log('12. a dirty worktree from an earlier run')
  check('the train stops', err !== null && /merge-1 is dirty/.test(String(err)), String(err))
}

// --- 13. no ws ---
{
  let err = null
  try {
    await runScript({ args: { parallel: [pr(1)] }, reply: base })
  } catch (e) {
    err = e
  }
  console.log('13. args.ws missing')
  check('it says so', err !== null && /args.ws is required/.test(String(err)), String(err))
}

// --- 14. slots is capped by the queue, and the gate is reached with slots=1 ---
{
  const r = await runScript({ args: { ws: '/ws', parallel: [pr(1)], slots: 8 }, reply: base })
  console.log('14. more slots than PRs')
  check('one slot only', r.out.slots === 1, r.out.slots)
  check('merged', r.out.merged === 1)
}

// --- 15. two PRs that touch iOS are never prepped at once ---
{
  const r = await runScript({
    args: {
      ws: '/ws',
      parallel: [
        pr(1, { files: ['iphone/Maps/Core/NoGps/MWMNoGps.mm'] }),
        pr(2, { files: ['libs/map/nogps/engine.cpp'] }),
        pr(3, { files: ['xcode/map/map.xcodeproj/project.pbxproj'] }),
        pr(4, { files: ['iphone/Maps/UI/Help/AboutController/AboutController.swift'] }),
      ],
      slots: 4,
    },
    reply: base,
  })
  console.log('15. three of four PRs touch iphone/ or xcode/')
  check('all four merged', r.out.merged === 4, r.out.results.map((x) => [x.pr, x.outcome, x.set]))
  const sets = Object.fromEntries(r.out.results.map((x) => [x.pr, x.set]))
  check('the first iOS PR stays parallel', sets[1] === 'parallel', sets)
  check('the one PR with no iOS files stays parallel', sets[2] === 'parallel', sets)
  check('the other iOS PRs moved to serial', sets[3] === 'serial' && sets[4] === 'serial', sets)
  check('only two slots were asked for', r.out.slots === 2, r.out.slots)
  check('the log says why', r.logs.some((m) => /#3, #4 moved to the serial set/.test(m)), r.logs)
  // The moved ones run one at a time, after the parallel merges: that is the point of moving them.
  const m3 = r.order.indexOf('+merge:#3')
  const u4 = r.order.indexOf('+update:#4')
  check('#4 starts only after #3 merged', u4 > m3 && m3 > 0, { m3, u4 })
}

// --- 16. one iOS PR alone still goes in parallel ---
{
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1, { files: ['iphone/Maps/Core/NoGps/MWMNoGps.mm'] }), pr(2, { files: ['libs/a.cpp'] })], slots: 2 },
    reply: base,
  })
  console.log('16. a single iOS PR in the parallel set')
  check('both stay parallel', r.out.results.every((x) => x.set === 'parallel'), r.out.results.map((x) => [x.pr, x.set]))
  check('two preps at once', prepPeak(r.peak) === 2, r.peak)
  check('nothing was moved', !r.logs.some((m) => /moved to the serial set/.test(m)), r.logs)
}

// --- 18. a firmware PR: its own repo, branch, worktree and CI checks ---
{
  const prompts = {}
  const r = await runScript({
    args: {
      ws: '/ws',
      parallel: [pr(1), pr(19, { repo: 'Ramzess-II/ELMandIMU', files: ['main/power.c'] })],
      slots: 2,
    },
    reply: (label, opts, prompt) => {
      prompts[label] = prompt
      return base(label)
    },
  })
  console.log('18. one app PR and one firmware PR')
  check('both merged', r.out.merged === 2, r.out.results.map((x) => [x.pr, x.repo, x.outcome]))
  const fw = r.out.results.find((x) => x.pr === 19)
  check('the repo is in the report', fw.repo === 'Ramzess-II/ELMandIMU', fw)
  check('the firmware steps are labelled apart', Object.keys(prompts).some((l) => l === 'update:fw#19'), Object.keys(prompts))
  const u = prompts['update:fw#19']
  check('it works in the -fw worktree', /\/ws\/worktrees\/merge-\d-fw/.test(u), u.slice(0, 400))
  check('main, not master', /origin\/main/.test(u) && !/origin\/master/.test(u), u.slice(0, 600))
  check('the worktree is made with plain git and keys linked', /git -C \/ws\/firmware worktree add/.test(u) && /ln -sfn \/ws\/firmware\/keys/.test(u), u)
  // Without the main checkout's sdkconfig the build takes the esp32 target and secure boot v1, and signing fails.
  check('sdkconfig is copied in too', /cp \/ws\/firmware\/sdkconfig/.test(u), u)
  check('gh is pointed at the firmware repo', /-R Ramzess-II\/ELMandIMU/.test(u) && !/-R Ramzess-II\/NoNGPS-Maps/.test(u), u)
  const g = prompts['merge:fw#19']
  check('the gate builds the firmware', /idf\.py build/.test(g), g.slice(0, 200))
  check('an unbuilt firmware PR is refused, not merged', /don't merge it/.test(g) && /"blocked" with "not built/.test(g) && !/landed unbuilt/.test(g), g)
  check('the gate waits for the firmware PR\'s checks', /gh pr checks 19 -R Ramzess-II\/ELMandIMU/.test(g) && !/No CI to wait for/.test(g), g)
  check('the gate merges into main', /checkout --force -B train\/gate refs\/remotes\/origin\/main/.test(g), g.slice(0, 200))
  // A gate worktree removed under the run is remade, with the firmware's keys/ and sdkconfig.
  check('the firmware gate remakes a missing worktree with keys and sdkconfig', /leftover directory\), somebody removed it/.test(g)
    && /worktree add[^\n]*merge-train-fw[^\n]*\n?[^\n]*ln -sfn \/ws\/firmware\/keys \/ws\/worktrees\/merge-train-fw\/keys && cp \/ws\/firmware\/sdkconfig \/ws\/worktrees\/merge-train-fw\/sdkconfig/.test(g.replace(/\\\n/g, '')), g.slice(0, 1500))
  check('the app gate remakes it with the helper', /nogps_worktree\.sh add merge-train/.test(prompts['merge:#1']), prompts['merge:#1'].slice(0, 800))
  const m = prompts['merge:#1']
  check('a leftover directory counts as gone', /worktree list --porcelain/.test(m) && /rm -rf \/ws\/worktrees\/merge-train/.test(m), m.slice(0, 900))
  check('the app remake keeps unpushed commits of the old branch', /rev-list feature\/merge-train --not --remotes/.test(m) && /branch -m feature\/merge-train/.test(m), m.slice(0, 1200))
  // The app PR is untouched by all this.
  const a = prompts['update:#1']
  check('the app PR still uses master and the helper', /origin\/master/.test(a) && /nogps_worktree\.sh add merge-\d/.test(a), a.slice(0, 400))
  check('the app gate still waits for CI', /gh pr checks/.test(prompts['merge:#1']), prompts['merge:#1'].slice(0, 200))
}

// --- 19. the two repos number their PRs apart ---
{
  const r = await runScript({
    args: {
      ws: '/ws',
      parallel: [pr(19), pr(19, { repo: 'Ramzess-II/ELMandIMU' })],
      serial: [pr(19, { repo: 'Ramzess-II/ELMandIMU' })], // the same firmware PR again: taken once
      slots: 2,
    },
    reply: base,
  })
  console.log('19. #19 in both repos')
  check('both are taken', r.out.results.length === 2, r.out.results.map((x) => [x.pr, x.repo]))
  check('one of each repo', new Set(r.out.results.map((x) => x.repo)).size === 2, r.out.results.map((x) => x.repo))
  check('both merged', r.out.merged === 2)
}

// --- 20. a repo the train doesn't know ---
{
  let err = null
  try {
    await runScript({ args: { ws: '/ws', parallel: [pr(1, { repo: 'someone/else' })] }, reply: base })
  } catch (e) {
    err = e
  }
  console.log('20. a PR of an unknown repo')
  check('the queue is refused before any agent runs', err !== null && /unknown repo someone\/else/.test(String(err)), String(err))
}

// --- 21. a PR opened from one of our own forks: its head and its push go to that fork's remote ---
{
  const prompts = {}
  const r = await runScript({
    args: {
      ws: '/ws',
      parallel: [
        pr(19, { repo: 'Ramzess-II/ELMandIMU', headOwner: 'koloboid', files: ['components/net/net.c'] }),
        pr(1), // a PR of a branch of the repo itself, to show nothing changed for it
      ],
      slots: 2,
    },
    reply: (label, opts, prompt) => {
      prompts[label] = prompt
      // Round 1 of the fork PR's review finds something, so the fix step runs and its prompt can be checked.
      if (label === 'review:fw#19/1') return { findings: [{ file: 'components/net/net.c', summary: 'a finding' }] }
      return base(label)
    },
  })
  console.log('21. a PR from our own fork')
  check('both merged', r.out.merged === 2, r.out.results.map((x) => [x.pr, x.repo, x.outcome]))
  const u = prompts['update:fw#19']
  check('the fork is added as a remote of the main checkout',
    /git -C \/ws\/firmware remote add koloboid git@github\.com:koloboid\/ELMandIMU\.git/.test(u), u.slice(0, 900))
  check('the head comes from the fork', /refs\/remotes\/koloboid\/feature\/p19/.test(u), u.slice(0, 900))
  check('the push goes back to the fork', /push koloboid HEAD:refs\/heads\/feature\/p19/.test(u), u)
  check('the base still comes from origin', /fetch -q origin/.test(u) && /merge --no-edit origin\/main/.test(u), u)
  const f = prompts['fix:fw#19/1']
  check('the fix step ran', f !== undefined, Object.keys(prompts))
  check('a fix is pushed to the fork too', f !== undefined && /push koloboid HEAD:refs\/heads\/feature\/p19/.test(f), f)
  const g = prompts['merge:fw#19']
  check('the gate merges the fork ref', /merge --no-edit refs\/remotes\/koloboid\/feature\/p19/.test(g), g.slice(0, 2000))
  check('the gate takes the base from origin', /-B train\/gate refs\/remotes\/origin\/main/.test(g), g.slice(0, 2000))
  // A PR of a branch of the repo keeps origin and adds no remote.
  const a = prompts['update:#1']
  check('a PR of the repo itself still uses origin',
    /refs\/remotes\/origin\/feature\/p1/.test(a) && /push origin HEAD:refs\/heads\/feature\/p1/.test(a), a.slice(0, 900))
  check('no remote is added for it', !/remote add/.test(a), a.slice(0, 900))
}

// --- 22. a fork of somebody else: refused before any agent runs ---
{
  let err = null
  try {
    await runScript({
      args: { ws: '/ws', parallel: [pr(1, { headOwner: 'stranger' })] },
      reply: base,
    })
  } catch (e) {
    err = e
  }
  console.log('22. a PR from a stranger\'s fork')
  check('the queue is refused', err !== null && /fork of stranger/.test(String(err)), String(err))
}

// --- 23. a PR clean on the first pass is confirmed by Fable; Opus reviews, Sonnet fixes ---
{
  const models = {}
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1)], slots: 1, rounds: 3 },
    reply: (label, opts) => {
      models[label] = opts.model
      return base(label)
    },
  })
  console.log('23. a clean first pass is confirmed')
  check('the review runs on Opus', models['review:#1/1'] === 'opus', models)
  check('the confirmation runs on Fable', models['confirm:#1/1'] === 'fable', models)
  check('the PR merges after it', r.out.merged === 1, r.out.results)
  check('it spent no round of its own', r.out.results[0].rounds === 1, r.out.results)
}

// --- 24. the confirmation finds something: Sonnet fixes it, Opus reads it again ---
{
  const models = {}
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1)], slots: 1, rounds: 3 },
    reply: (label, opts) => {
      models[label] = opts.model
      if (label === 'confirm:#1/1') return { findings: [{ file: 'a.cpp', summary: 's', scenario: 'x' }] }
      return base(label)
    },
  })
  console.log('24. the confirmation finds something')
  check('the fix runs on Sonnet', models['fix:#1/1'] === 'sonnet', models)
  check('round 2 is a plain Opus review, not a second confirmation', models['review:#1/2'] === 'opus', models)
  check('no second confirmation', models['confirm:#1/2'] === undefined, models)
  check('the PR merges after the fix', r.out.merged === 1 && r.out.results[0].rounds === 2, r.out.results)
}

// --- 25. a round that found something is not confirmed: its fixes were re-read ---
{
  const seen = []
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1)], slots: 1, rounds: 3 },
    reply: (label) => {
      seen.push(label)
      if (label === 'review:#1/1') return { findings: [{ file: 'a.cpp', summary: 's', scenario: 'x' }] }
      return base(label)
    },
  })
  console.log('25. no confirmation after a find-and-fix round')
  check('Fable never ran', !seen.some((l) => l.startsWith('confirm')), seen)
  check('merged in two rounds', r.out.merged === 1 && r.out.results[0].rounds === 2, r.out.results)
}

// --- 26. rounds=1: the confirmation still runs, it is not a round ---
{
  const seen = []
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1)], slots: 1, rounds: 1 },
    reply: (label) => {
      seen.push(label)
      return base(label)
    },
  })
  console.log('26. rounds=1')
  check('the confirmation runs', seen.includes('confirm:#1/1'), seen)
  check('the PR merges', r.out.merged === 1 && r.out.results[0].rounds === 1, r.out.results)
}

const finding = (extra = {}) => ({ file: 'a.cpp', line: 7, summary: 's', scenario: 'x', ...extra })

// --- 27. a PR at the review cap from earlier runs: no update, no review ---
{
  const r = await runScript({ args: { ws: '/ws', parallel: [pr(1, { reviews: 5 }), pr(2)], slots: 2 }, reply: base })
  console.log('27. a PR with 5 train reviews already')
  const one = r.out.results.find((x) => x.pr === 1)
  check('left open with the review limit', one.outcome === 'open' && /review limit: 5 train reviews/.test(one.reason), one)
  check('no update or review of it ran', !r.order.some((o) => /^\+(update|review|confirm|fix|merge):#1\b/.test(o)), r.order)
  check('its count is in the report', one.reviews === 5, one)
  check('the other PR still merged', r.out.results.find((x) => x.pr === 2).outcome === 'merged', r.out.results)
}

// --- 28. reviews: 3 and findings every round: two more reviews, then the cap, before --rounds ---
{
  const seen = []
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1, { reviews: 3 })], slots: 1, rounds: 3 },
    reply: (label) => {
      seen.push(label)
      return label.startsWith('review') ? { findings: [finding()] } : base(label)
    },
  })
  console.log('28. the cap stops a PR before --rounds does')
  const one = r.out.results[0]
  check('two reviews ran', seen.filter((l) => l.startsWith('review')).length === 2, seen)
  check('no round 3', !seen.includes('review:#1/3'), seen)
  check('open with the review limit', one.outcome === 'open' && /review limit: 5 train reviews/.test(one.reason), one)
  check('reviews counted to 5', one.reviews === 5 && one.rounds === 2, one)
  check('the reason says the last fixes went unreviewed', /round 2 fixes pushed unreviewed/.test(one.reason), one)
}

// --- 29. reviews: 4 and a clean round 1: no review left for the confirmation ---
{
  const seen = []
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1, { reviews: 4 })], slots: 1 },
    reply: (label) => {
      seen.push(label)
      return base(label)
    },
  })
  console.log('29. a clean first pass with no review left to confirm it')
  const one = r.out.results[0]
  check('no confirmation ran', !seen.some((l) => l.startsWith('confirm')), seen)
  check('it never reached the gate', !seen.some((l) => l.startsWith('merge')), seen)
  check('open, saying why', one.outcome === 'open' && /review limit: 5 .*confirm/.test(one.reason), one)
}

// --- 30. a cycle stops the PR before its fix: undo, and again ---
for (const kind of ['undo', 'again']) {
  const seen = []
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1)], slots: 1, rounds: 3 },
    reply: (label) => {
      seen.push(label)
      if (label === 'review:#1/1') return { findings: [finding()] }
      if (label === 'review:#1/2') return { findings: [finding({ cycle: { round: 1, kind } })] }
      return base(label)
    },
  })
  console.log(`30. a round 2 finding marked ${kind} of round 1`)
  const one = r.out.results[0]
  check('open as a review/fix cycle', one.outcome === 'open' && one.reason === `review/fix cycle: \`a.cpp:7\` ${kind} of round 1`, one)
  check('no fix for round 2', seen.includes('fix:#1/1') && !seen.includes('fix:#1/2'), seen)
  check('no round 3, no gate', !seen.includes('review:#1/3') && !seen.some((l) => l.startsWith('merge')), seen)
}

// --- 31. a cycle the confirmation finds stops the PR too ---
{
  const seen = []
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1)], slots: 1 },
    reply: (label) => {
      seen.push(label)
      if (label === 'confirm:#1/1') return { findings: [finding({ cycle: { round: 2, kind: 'again' } })] }
      return base(label)
    },
  })
  console.log('31. the confirmation marks a cycle against an earlier run')
  check('open as a cycle, no fix', /review\/fix cycle/.test(r.out.results[0].reason) && !seen.some((l) => l.startsWith('fix')), [r.out.results[0], seen])
}

// --- 32. round 3 sees round 1's findings, not only round 2's; every review is told about cycles ---
{
  const prompts = {}
  await runScript({
    args: { ws: '/ws', parallel: [pr(1)], slots: 1, rounds: 3 },
    reply: (label, opts, prompt) => {
      prompts[label] = prompt
      if (label === 'review:#1/1') return { findings: [finding({ summary: 'first-round-bug' })] }
      if (label === 'review:#1/2') return { findings: [finding({ summary: 'second-round-bug' })] }
      return base(label)
    },
  })
  console.log('32. the history reaches every later round')
  const p3 = prompts['review:#1/3'] || ''
  check('round 3 has round 1 and round 2', /first-round-bug/.test(p3) && /second-round-bug/.test(p3), p3.slice(0, 300))
  check('round 1 has no history', !/first-round-bug/.test(prompts['review:#1/1']))
  check('every review reads the earlier runs and the cycle rule',
    ['review:#1/1', 'review:#1/2', 'review:#1/3'].every((l) => /Merge-train fixes/.test(prompts[l]) && /undo:/.test(prompts[l]) && /again:/.test(prompts[l])))
}

// --- 33. the history survives a send-back by the gate ---
{
  const prompts = {}
  let gated = 0
  await runScript({
    args: { ws: '/ws', parallel: [pr(1)], slots: 1, rounds: 3 },
    reply: (label, opts, prompt) => {
      prompts[label] = prompt
      if (label === 'review:#1/1') return { findings: [finding({ summary: 'first-round-bug' })] }
      if (label === 'merge:#1' && ++gated === 1) return { status: 'stale', staleFiles: ['a.cpp'] }
      return base(label)
    },
  })
  console.log('33. a stale send-back keeps the rounds of the first prep')
  check('round 3 after the send-back still has round 1', /first-round-bug/.test(prompts['review:#1/3'] || ''), Object.keys(prompts))
}

// --- 34. --max-reviews raises the cap for the run ---
{
  const r = await runScript({ args: { ws: '/ws', parallel: [pr(1, { reviews: 5 })], slots: 1, maxReviews: 8 }, reply: base })
  console.log('34. maxReviews: 8 lets a PR with 5 through')
  check('merged', r.out.merged === 1, r.out.results)
  check('the review and its confirmation were counted', r.out.results[0].reviews === 7, r.out.results[0])
}

// --- 35. the serial set is capped the same way ---
{
  const r = await runScript({ args: { ws: '/ws', serial: [pr(1, { reviews: 6 })] }, reply: base })
  console.log('35. a serial PR over the cap')
  check('open with the review limit, nothing ran', /review limit: 6/.test(r.out.results[0].reason) && !r.order.some((o) => o.startsWith('+update')), r.out.results)
}

// --- 17. a bigger mixed run, repeated: it always terminates and merges everything ---
{
  let bad = 0
  for (let i = 0; i < 25; i++) {
    const r = await runScript({
      args: {
        ws: '/ws',
        parallel: [pr(1), pr(2), pr(3), pr(4), pr(5), pr(6)],
        serial: [pr(7), pr(8)],
        slots: 3,
        rounds: 3,
      },
      reply: (label) => {
        if (label.startsWith('review') && Math.random() < 0.35)
          return { findings: [{ file: 'a.cpp', summary: 's', scenario: 'x' }] }
        if (label.startsWith('merge') && Math.random() < 0.2) return { status: 'stale', staleFiles: ['a.cpp'] }
        return base(label)
      },
    })
    if (r.out.results.length !== 8) bad++
  }
  console.log('17. 25 runs of 8 PRs with random findings and stale masters')
  check('every PR is accounted for in every run', bad === 0, { bad })
}

{
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1)], slots: 1 },
    reply: (label) => (label.startsWith('merge') ? { status: 'merged', mergeCommit: 'c1', remade: true } : base(label)),
  })
  console.log('20. the gate reports that it remade its worktree')
  check('the report says so', /remade/.test(r.out.results[0].reason), r.out.results[0])
}

{
  const prompts = {}
  const r = await runScript({
    args: { ws: '/ws', parallel: [], serial: [pr(1)], slots: 1 },
    reply: (label, opts, prompt) => {
      prompts[label] = prompt
      return label.startsWith('update') ? { ...base(label), remade: true } : base(label)
    },
  })
  console.log('20b. the serial update step reports that it remade the gate worktree')
  check('the report says so', /remade/.test(r.out.results[0].reason), r.out.results[0])
  check('the update prompt treats a prunable worktree as gone', /prunable/.test(prompts['update:#1']) && /Report remade true/.test(prompts['update:#1']), prompts['update:#1'])
}

{
  const r = await runScript({
    args: { ws: '/ws', parallel: [], serial: [pr(1)], slots: 1 },
    reply: (label) => (label.startsWith('update') ? { status: 'conflict', reason: 'plain conflict', remade: true } : base(label)),
  })
  console.log('20c. a serial update that remade the gate and then stopped still says so')
  check('the report says so', /remade/.test(r.out.results[0].reason), r.out.results[0])
}

// --- 24. the clean step names its own branches and stays inside its own worktrees ---
{
  let appOnly = ''
  let both = ''
  await runScript({
    args: { ws: '/ws', parallel: [pr(1), pr(2)], slots: 2 },
    reply: (label, opts, prompt) => {
      if (label === 'clean') appOnly = prompt
      return base(label)
    },
  })
  await runScript({
    args: { ws: '/ws', parallel: [pr(1), pr(19, { repo: 'Ramzess-II/ELMandIMU', files: ['main/power.c'] })], slots: 2 },
    reply: (label, opts, prompt) => {
      if (label === 'clean') both = prompt
      return base(label)
    },
  })
  console.log('24. clean touches only what the run made')
  check('no train/* glob', !/refs\/heads\/train\/\*/.test(appOnly.replace(/Never glob refs\/heads\/train\/\*/, '')) && !/train\/\*'/.test(appOnly), appOnly)
  check('app-only run names its branches', /\/app: train\/1, train\/2, train\/gate/.test(appOnly), appOnly)
  check('app-only run leaves the firmware repo out', !/\/ws\/firmware: train/.test(appOnly), appOnly)
  check('both-repo run names each repo\'s branches', /\/app: train\/1, train\/gate/.test(both) && /\/firmware: train\/19, train\/gate/.test(both), both)
  check('the closed list is stated', /must not list worktrees to tidy/.test(appOnly) && /merge-train, merge-1, merge-2\b/.test(appOnly), appOnly)
  console.log('25. build and test commands go through nogps_quiet.sh')
  const bare = SRC.split('\n').filter((l) => /(&& |then |^)(just test|\.\/gradlew|idf\.py build|cmake --build|ctest)/.test(l) && !/QUIET|nogps_quiet/.test(l))
  check('firmware build takes the script from the app checkout', /FW_QUIET = .*\$\{APP\}\/\$\{QUIET\}/.test(SRC) && /FW_BUILD = .*\$\{FW_QUIET\} idf\.py build/.test(SRC))
  check('no bare build or test command in a prompt', bare.length === 0, bare.join('\n'))
}

// --- 36. a server PR: its own repo, main branch, npm worktree and checks ---
{
  const prompts = {}
  const SRV = 'koloboid/NoNGPS-Server'
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1), pr(7, { repo: SRV, files: ['src/holes/routes.ts'] })], slots: 2 },
    reply: (label, opts, prompt) => {
      prompts[label] = prompt
      return base(label)
    },
  })
  console.log('36. one app PR and one server PR')
  check('both merged', r.out.merged === 2, r.out.results.map((x) => [x.pr, x.repo, x.outcome]))
  check('the repo is in the report', r.out.results.find((x) => x.pr === 7).repo === SRV)
  check('the server steps are labelled apart', 'update:srv#7' in prompts, Object.keys(prompts))
  const u = prompts['update:srv#7']
  check('it works in the -srv worktree', /\/ws\/worktrees\/merge-\d-srv/.test(u), u.slice(0, 400))
  check('main, not master', /origin\/main/.test(u) && !/origin\/master/.test(u), u.slice(0, 600))
  check('the worktree is plain git with npm ci', /git -C \/ws\/server worktree add/.test(u) && /npm ci/.test(u), u)
  check('no firmware keys for the server', !/sdkconfig|keys\//.test(u), u)
  check('gh is pointed at the server repo', /-R koloboid\/NoNGPS-Server/.test(u) && !/-R Ramzess-II/.test(u), u)
  const g = prompts['merge:srv#7']
  check('the gate runs the server checks', /npm test/.test(g) && /npm run typecheck/.test(g) && !/idf\.py/.test(g), g)
  check('an untested server PR is refused', /"blocked" with\s+"not tested/.test(g.replace(/\\\n/g, '')) && /don't merge it/.test(g), g)
  check('the gate waits for its checks', /gh pr checks 7 -R koloboid\/NoNGPS-Server/.test(g), g)
  check('the gate checks start with npm ci', /npm ci && [^\n]*npm run format:check/.test(g), g)
  check('the gate remakes a missing worktree with npm ci', /worktree add[^\n]*merge-train-srv/.test(g) && /npm ci/.test(g), g.slice(0, 1500))
  let clean = ''
  await runScript({
    args: { ws: '/ws', parallel: [pr(7, { repo: SRV })], slots: 1 },
    reply: (label, opts, prompt) => {
      if (label === 'clean') clean = prompt
      return base(label)
    },
  })
  check('clean removes the server worktree with git and names its branches', /git -C \/ws\/server worktree remove --force/.test(clean) && /\/server: train\/7, train\/gate/.test(clean), clean)
  check('a PR of an unknown repo is refused', await runScript({ args: { ws: '/ws', parallel: [pr(1, { repo: 'x/y' })] }, reply: base }).then(() => false, () => true))
}

// --- 37. a box tester PR: its own repo, main branch, flutter worktree and checks ---
{
  const prompts = {}
  const BT = 'koloboid/NoNGPS-BoxTester'
  const r = await runScript({
    args: { ws: '/ws', parallel: [pr(1), pr(9, { repo: BT, files: ['lib/main.dart'] })], slots: 2 },
    reply: (label, opts, prompt) => {
      prompts[label] = prompt
      return base(label)
    },
  })
  console.log('37. one app PR and one box tester PR')
  check('both merged', r.out.merged === 2, r.out.results.map((x) => [x.pr, x.repo, x.outcome]))
  check('the repo is in the report', r.out.results.find((x) => x.pr === 9).repo === BT)
  check('the tester steps are labelled apart', 'update:bt#9' in prompts, Object.keys(prompts))
  const u = prompts['update:bt#9']
  check('it works in the -bt worktree', /\/ws\/worktrees\/merge-\d-bt/.test(u), u.slice(0, 400))
  check('main, not master', /origin\/main/.test(u) && !/origin\/master/.test(u), u.slice(0, 600))
  check('the worktree is plain git with flutter pub get', /git -C \/ws\/box-tester worktree add/.test(u) && /flutter pub get/.test(u), u)
  check('no firmware keys or npm for the tester', !/sdkconfig|keys\/|npm ci/.test(u), u)
  check('gh is pointed at the tester repo', /-R koloboid\/NoNGPS-BoxTester/.test(u) && !/-R Ramzess-II/.test(u), u)
  const g = prompts['merge:bt#9']
  check('the gate runs analyze and test', /flutter analyze/.test(g) && /flutter test/.test(g) && !/idf\.py|npm test/.test(g), g)
  check('an untested tester PR is refused', /"blocked"\s+with\s+"not tested/.test(g.replace(/\\\n/g, '')) && /don't merge it/.test(g), g)
  check('the author rule holds', /koloboid and Ramzess-II/.test(g), g)
  check('the gate waits for its checks', /gh pr checks 9 -R koloboid\/NoNGPS-BoxTester/.test(g), g)
  check('the gate remakes a missing worktree with pub get', /worktree add[^\n]*merge-train-bt/.test(g) && /flutter pub get/.test(g), g.slice(0, 1500))
  let clean = ''
  await runScript({
    args: { ws: '/ws', parallel: [pr(9, { repo: BT })], slots: 1 },
    reply: (label, opts, prompt) => {
      if (label === 'clean') clean = prompt
      return base(label)
    },
  })
  check('clean removes the tester worktree with git and names its branches', /git -C \/ws\/box-tester worktree remove --force/.test(clean) && /\/box-tester: train\/9, train\/gate/.test(clean), clean)
}

console.log(failures ? `\n${failures} check(s) FAILED` : '\nall checks passed')
process.exit(failures ? 1 : 0)
