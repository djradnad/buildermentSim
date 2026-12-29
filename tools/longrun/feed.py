#!/usr/bin/env python3
"""Feed the longrun queue from tools/longrun/backlog.json.

Runs at the end of every longrun run (the feed job), because schedule and
workflow_run only fire from the default branch, and with --once as the last
step of every matrix job, so the next entry starts when runners free up and
not only when a whole run is done.  It sums the timeouts of the
longrun jobs that are queued or running, then walks the backlog in order and
starts each entry while the sum stays under cap_hours (an entry always starts
when nothing is queued or running, and the first entry a walk starts may go over
the cap when fewer than LOW_JOBS matrix jobs are live, so a large park cannot leave
runners idle behind a few long jobs).  It stops at the first entry that does
not fit, so the order is kept.

The chain must not die: when an entry does not fit, nothing was started and no
other live run has a feed job of its own (runs of older commits have none), this
feed waits for the load to drop, checking every 15 min for up to 5 h, then
starts the entry anyway.
Feeds of different runs may walk at once (no concurrency group: a pending job
in a group is cancelled by the next one, which marked whole runs cancelled).
A start that fails because another feed started the entry first is skipped.
Only the newest running feed walks: a feed that sees a feed job of another run
that started after its own (ties: the higher run id) exits, at the start and at
every poll, so a burst of finishing runs cannot start the backlog many times
over against the same load.
--once walks only when this job and the live matrix jobs other than it leave a
runner free (fewer than LOW_JOBS), and never waits.
Any other API error is printed as a ::error:: annotation, ends the walk and
fails the job, so a red feed job means the chain may have stopped.

Entries (only content committed on the branch is ever started):
  {"park": SHA}
      A commit whose tools/longrun/jobs.json is {"park": true, "jobs": [...]}.
      Its push made a run whose plan emitted no jobs (attempt 1).  The feed
      re-runs that run; attempt 2 plans the parked jobs.  Done once an attempt
      >= 2 planned jobs, unless jobs of its latest attempt were cancelled
      before a runner took them (queue expiry): then its failed jobs are re-run
      (rerun-failed-jobs, counted against the cap), again on every attempt
      that loses jobs this way; the cap then under-counts when real failures of
      that attempt are re-run with the lost jobs.  While the plan job of its
      attempt 1 has not completed, or a re-run's matrix jobs are not all listed yet (the
      load would not count them), later entries wait, so parks start in
      backlog order (only the plan: a run is not completed while its own feed
      runs, and that feed must not wait for itself).  The same holds while a
      re-run's plan job has not completed, so feeds that walk at once do not
      start the next park before the jobs of this one are queued.  A re-run
      whose matrix jobs were not all listed when this walk took its load (another
      feed started it after that, or its plan was still running) also makes later
      entries wait, since the load does not count all its jobs.  A run whose workflow
      cannot plan on a re-run (the plan step before the fix read changed files
      from the push payload, which has none) is skipped: its jobs need a new
      park commit.  So is a park
      whose attempt >= 3 still planned nothing (an ::error::, never retried).
  {"rerun_failed": RUN_ID, "attempt": A}
      Re-runs the cancelled and failed jobs of that run.  Done when the run is
      past attempt A or none of its jobs were cancelled or failed.  Skipped
      (not blocking) while the run is still going.

  python tools/longrun/feed.py [--dry-run] [--once]
"""
import json, os, re, subprocess, sys, time
from datetime import datetime, timezone

REPO = os.environ.get('GITHUB_REPOSITORY', 'djradnad/buildermentSim')
WF = 'longrun.yml'
BACKLOG = 'tools/longrun/backlog.json'
DEFAULT_TIMEOUT = 20500
BAD = ('cancelled', 'failure', 'timed_out')
POLL, PATIENCE = 900, 18000
LOW_JOBS = 20                                      # 20 runners


def gh(path, method='GET', tries=9):
    """gh api with retries: a GET on any error, a POST only on a 5xx or a network error (not on a 4xx answer);
    the waits double from 15 s up to 10 min (about 36 min in all), so an outage of the API does not stop the chain"""
    for t in range(tries):
        p = subprocess.run(['gh', 'api', '-X', method, path], capture_output=True, text=True)
        if p.returncode == 0:
            return json.loads(p.stdout) if p.stdout.strip() else None
        err = p.stderr.strip()
        if t == tries - 1 or (method != 'GET' and re.search(r'HTTP 4\d\d', err)):
            raise RuntimeError(f'{method} {path}: {err}')
        print(f'retry {t + 1}: {method} {path}: {err}', flush=True)
        time.sleep(min(15 * 2 ** t, 600))


def git(*a):
    return subprocess.run(['git', *a], capture_output=True, text=True)


def jobs_at(sha):
    p = git('show', f'{sha}:tools/longrun/jobs.json')
    if p.returncode:
        return None
    return json.loads(p.stdout)


def job_seconds(x):
    """a job's wall-time bound: its --budget (lns: timeout is per band) or its timeout (woabj: per part, the
    parts separated by ';'; bench: per run, specs x seeds x configs; abbench's default seeds are 1,2)"""
    b = re.search(r'--budget (\d+)', x.get('args', ''))
    if b:
        return int(b.group(1))
    if x.get('solver') == 'bench':     # abbench runs every spec x seed x config one after another, each up to timeout
        a = x.get('args', '')
        c = re.search(r"--configs '([^']*)'", a) or re.search(r'--configs (\S+)', a)
        s = re.search(r'--seeds (\S+)', a)
        runs = (len([q for q in c.group(1).split(';') if q]) if c else 1) * (len(s.group(1).split(',')) if s else 2) * \
            len(x.get('spec', '').split())
        return int(x['timeout']) * runs
    return int(x['timeout']) * (x.get('args', '').count(';') + 1 if x.get('solver') == 'woabj' else 1)


def timeouts_at(sha, cache={}):
    if sha not in cache:
        j = jobs_at(sha)
        if isinstance(j, dict):
            j = j.get('jobs', [])
        cache[sha] = {x['name']: job_seconds(x) for x in (j or [])}
    return cache[sha]


def run_jobs(run_id, attempt=None):
    path = (f'repos/{REPO}/actions/runs/{run_id}/attempts/{attempt}/jobs' if attempt
            else f'repos/{REPO}/actions/runs/{run_id}/jobs')
    out, page = [], 1
    while True:                     # 50 a page: a page of 100 jobs of the 256-job park runs answers HTTP 502 every time
        r = gh(f'{path}?per_page=50&page={page}')
        out += r['jobs']
        if len(r['jobs']) < 50:
            return out
        page += 1


def matrix_name(job):
    m = re.match(r'run \(([^,)]+)', job['name'])
    return m.group(1).strip() if m else None


def job_hours(run, jobs):
    t = timeouts_at(run['head_sha'])
    return sum(t.get(matrix_name(j), DEFAULT_TIMEOUT) for j in jobs) / 3600


def workflow_at(sha):
    p = git('show', f'{sha}:.github/workflows/{WF}')
    return p.stdout if p.returncode == 0 else ''


def has_feed(sha):
    return 'feed.py' in workflow_at(sha)


def load_hours():
    """Hours of live matrix jobs, their count, the live runs other than
    this one whose feed job has not started yet, whether a feed job of
    another run started after this run's own, and for every live run (any status but completed, also one with
    no live matrix jobs) the number of its matrix jobs listed then (run id -> count)."""
    total, n, feeders, seen = 0.0, 0, 0, {}
    me = os.environ.get('GITHUB_RUN_ID')
    feeds = {}                                     # run id -> start of its running feed job
    for st in ('queued', 'in_progress', 'waiting', 'pending', 'requested'):
        runs = gh(f'repos/{REPO}/actions/workflows/{WF}/runs?status={st}&per_page=100')['workflow_runs']
        for run in runs:
            jobs = run_jobs(run['id'])
            seen[run['id']] = sum(1 for j in jobs if matrix_name(j))
            live = [j for j in jobs if j['status'] != 'completed' and matrix_name(j)]
            total += job_hours(run, live)
            n += len(live)
            fed = any(j['name'] == 'feed' and j['status'] in ('in_progress', 'completed') for j in jobs)
            feeders += str(run['id']) != me and has_feed(run['head_sha']) and not fed
            for j in jobs:
                if j['name'] == 'feed' and j['status'] == 'in_progress':
                    feeds[str(run['id'])] = (j['started_at'] or '', int(run['id']))
    newer = me in feeds and any(v > feeds[me] for k, v in feeds.items() if k != me)
    return total, n, feeders, newer, seen


def is_signed(sha, branch):
    return git('merge-base', '--is-ancestor', sha, f'origin/{branch}').returncode == 0


def unstarted(j):
    """A matrix job cancelled before any runner took it (it expired in the queue)."""
    return matrix_name(j) and j['conclusion'] == 'cancelled' and not j.get('runner_name')


def plan_entry(e, branch, seen=None):
    """Return (state, hours, action path, text); state is done, skip, block or ready.
    seen: run id -> matrix jobs listed when the load was taken, for the runs live then (None: not checked)."""
    if 'park' in e:
        sha = e['park']
        if not is_signed(sha, branch):
            return 'skip', 0, None, f'park {sha[:7]}: not on {branch}'
        j = jobs_at(sha)
        if not (isinstance(j, dict) and j.get('park') is True):
            return 'skip', 0, None, f'park {sha[:7]}: jobs.json there is not parked'
        runs = [r for r in gh(f'repos/{REPO}/actions/workflows/{WF}/runs?head_sha={sha}&per_page=10')['workflow_runs']
                if r['event'] == 'push']
        if not runs:
            return 'skip', 0, None, f'park {sha[:7]}: no run yet'
        run = runs[0]
        hours = sum(job_seconds(x) for x in j['jobs']) / 3600
        txt = f"park {sha[:7]} run {run['id']} ({len(j['jobs'])} jobs, {hours:.0f} h)"
        if run['status'] != 'completed':
            rj = run_jobs(run['id'])
            if not any(j['name'] == 'plan' and j['status'] == 'completed' for j in rj):
                return 'block', hours, None, txt + f": attempt {run['run_attempt']} not planned yet"   # later parks wait
            if run['run_attempt'] >= 2 and sum(1 for x in rj if matrix_name(x)) < len(j['jobs']):
                # planned, but its matrix jobs are not listed yet, so the load does not count them: later parks wait
                return 'block', hours, None, txt + f": attempt {run['run_attempt']} jobs not listed yet"
            if run['run_attempt'] >= 2 and seen is not None and seen.get(run['id'], -1) < len(j['jobs']):
                # not live or not fully listed when the load was taken, so the load does not count its jobs: later parks wait
                return 'block', hours, None, txt + f": attempt {run['run_attempt']} run {run['id']} not in the load snapshot"
            return 'skip', 0, None, txt + ': run not completed'
        if run['run_attempt'] >= 2:
            last = run_jobs(run['id'], run['run_attempt'])
            if any(matrix_name(j) for j in last):
                lost = [j for j in last if unstarted(j)]
                if not lost:
                    return 'done', 0, None, txt
                h = job_hours(run, lost)
                return ('ready', h, f"repos/{REPO}/actions/runs/{run['id']}/rerun-failed-jobs",
                        txt + f": attempt {run['run_attempt']} lost {len(lost)} jobs in the queue ({h:.0f} h)")
            if run['run_attempt'] >= 3:
                print(f"::error::park {sha[:7]} run {run['id']}: attempt {run['run_attempt']} planned nothing, not retried")
                return 'skip', 0, None, txt + f": attempt {run['run_attempt']} planned nothing, retry cap"
            if 'github.event.before' not in workflow_at(sha):
                return 'skip', 0, None, txt + f": attempt {run['run_attempt']} planned nothing, workflow there cannot plan: re-park"
            txt += f": attempt {run['run_attempt']} planned nothing"
        return 'ready', hours, f"repos/{REPO}/actions/runs/{run['id']}/rerun", txt
    rid, att = e['rerun_failed'], e['attempt']
    run = gh(f'repos/{REPO}/actions/runs/{rid}')
    txt = f'rerun_failed {rid} attempt {att}'
    if not is_signed(run['head_sha'], branch):
        return 'skip', 0, None, txt + ': head not on branch'
    if run['run_attempt'] != att:
        return 'done', 0, None, txt + f": at attempt {run['run_attempt']}"
    if run['status'] != 'completed':
        return 'skip', 0, None, txt + ': run not completed'
    bad = [j for j in run_jobs(rid, att) if j['conclusion'] in BAD and matrix_name(j)]
    if not bad:
        return 'done', 0, None, txt + ': nothing failed'
    hours = job_hours(run, bad)
    return 'ready', hours, f'repos/{REPO}/actions/runs/{rid}/rerun-failed-jobs', txt + f' ({len(bad)} jobs, {hours:.0f} h)'


def walk(entries, branch, cap, load, n, seen, dry, force=False):
    """Start entries in order; return (first entry that does not fit or None,
    whether anything started)."""
    started = False
    for e in entries:
        state, hours, action, txt = plan_entry(e, branch, seen)
        if state == 'block':
            print(f'wait  {txt}')
            return e, started
        if state != 'ready':
            print(f'{state:5} {txt}'); continue
        low = n < LOW_JOBS and not started         # n is stale once this walk started anything
        if load > 0 and load + hours > cap and not (force or low):
            print(f'wait  {txt}: {load:.0f} + {hours:.0f} > {cap:.0f}, {n} live jobs')
            return e, started
        over = load > 0 and load + hours > cap
        why = 'no other feeder' if force else f'{n} live jobs < {LOW_JOBS}'
        print(f"{'would' if dry else 'start'} {txt}" + (f' (over cap: {why})' if over else ''))
        if not dry:
            try:
                gh(action, 'POST')
            except RuntimeError:
                if plan_entry(e, branch)[0] == 'ready':
                    raise
                print(f'stop  {txt}: started by another feed'); return e, started   # its jobs are not counted yet
        load += hours
        force, started = False, True
    return None, started


def refresh_site(max_age=3 * 3600):
    """GitHub may skip the site workflow's 3 h schedule: start it when its newest run is older than max_age.
    One try, never raises, so it cannot stop or delay the chain."""
    base = f'repos/{REPO}/actions/workflows/pages.yml'
    try:
        r = subprocess.run(['gh', 'api', f'{base}/runs?per_page=1'], capture_output=True, text=True, timeout=60)
        runs = json.loads(r.stdout)['workflow_runs']
        if runs:
            t = datetime.strptime(runs[0]['created_at'], '%Y-%m-%dT%H:%M:%SZ').replace(tzinfo=timezone.utc)
            if (datetime.now(timezone.utc) - t).total_seconds() < max_age:
                return False
        r = subprocess.run(['gh', 'api', '-X', 'POST', f'{base}/dispatches', '-f', 'ref=main'], capture_output=True, text=True, timeout=60)
        print('site refresh:', 'started' if r.returncode == 0 else r.stderr.strip(), flush=True)
        return r.returncode == 0
    except Exception as ex:
        print(f'site refresh skipped: {ex}', flush=True)
        return False


def main():
    dry, once = '--dry-run' in sys.argv, '--once' in sys.argv
    if not dry:
        refresh_site()
    if not os.path.exists(BACKLOG):
        print('no backlog'); return
    b = json.load(open(BACKLOG))
    branch, cap = b['branch'], float(b['cap_hours'])
    git('fetch', '-q', 'origin', branch)
    try:
        waited = 0
        while True:
            load, n, feeders, newer, seen = load_hours()
            if once:
                n -= 1                             # this matrix job, about to end
                print(f'once: {n} other live jobs, {LOW_JOBS} runners')
                if n < LOW_JOBS:
                    walk(b['entries'], branch, cap, load, n, seen, dry)
                return
            if newer and not dry:
                print('a newer feed is running: exiting'); return
            print(f'load {load:.0f} h in {n} jobs, cap {cap:.0f} h, {feeders} other live runs with a feed job')
            # A run started here has a feed job of its own, so the chain lives on.
            blocked, started = walk(b['entries'], branch, cap, load, n, seen, dry, force=waited >= PATIENCE)
            if blocked is None or started or feeders or dry:
                return
            print(f'no other feeder: checking again in {POLL // 60} min')
            time.sleep(POLL)
            waited += POLL
            git('fetch', '-q', 'origin', branch)
    except Exception as ex:
        print(f'::error::feed failed, the longrun chain may have stopped: {ex}')
        sys.exit(1)


if __name__ == '__main__':
    main()
