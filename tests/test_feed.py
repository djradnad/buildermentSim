"""Replays of tools/longrun/feed.py decisions on a fake Actions API (no network, no git).

Run with: python -m pytest tests/test_feed.py   (or python tests/test_feed.py)
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'tools', 'longrun'))
import feed  # noqa: E402

PARK = {'park': True, 'jobs': [{'name': f'j{i}', 'timeout': 3600} for i in range(4)]}


def fake(monkeypatch, runs, jobs):
    """runs: sha -> run dict; jobs: run id -> list of job dicts"""
    def gh(path, method='GET', tries=9):
        if method == 'POST':
            gh.posts.append(path); return None
        if '/runs?head_sha=' in path:
            sha = path.split('head_sha=')[1].split('&')[0]
            return {'workflow_runs': [runs[sha]] if sha in runs else []}
        if '/runs?status=' in path:
            st = path.split('status=')[1].split('&')[0]
            return {'workflow_runs': [r for r in runs.values() if r['status'] == st]}
        raise AssertionError(path)
    gh.posts = []
    monkeypatch.setattr(feed, 'gh', gh)
    monkeypatch.setattr(feed, 'run_jobs', lambda rid, attempt=None: jobs.get(rid, []))
    monkeypatch.setattr(feed, 'jobs_at', lambda sha: PARK)
    monkeypatch.setattr(feed, 'is_signed', lambda sha, branch: True)
    monkeypatch.setattr(feed, 'workflow_at', lambda sha: 'github.event.before feed.py')
    return gh


def listed(n, status='queued'):
    return [{'name': 'plan', 'status': 'completed', 'conclusion': 'success'}] + \
           [{'name': f'run (j{i}, own, x)', 'status': status, 'conclusion': None} for i in range(n)]


def test_park_started_after_the_snapshot_blocks(monkeypatch):
    # The case of feed job 161628644081: park X was re-run by another feed after this
    # feed took its load, and by the time the walk reads X its jobs are all listed.
    runs = {'x' * 40: {'id': 1, 'status': 'completed', 'run_attempt': 1, 'event': 'push', 'head_sha': 'x' * 40},
            'y' * 40: {'id': 2, 'status': 'completed', 'run_attempt': 1, 'event': 'push', 'head_sha': 'y' * 40}}
    jobs = {}
    gh = fake(monkeypatch, runs, jobs)
    load, n, feeders, newer, seen = feed.load_hours()
    assert (load, n, seen) == (0, 0, {})
    runs['x' * 40].update(status='in_progress', run_attempt=2)           # another feed starts X
    jobs[1] = listed(4)
    entries = [{'park': 'x' * 40}, {'park': 'y' * 40}]
    blocked, started = feed.walk(entries, 'b', 320, load, n, seen, dry=False)
    assert blocked == entries[0] and not started and gh.posts == []
    state, _, _, txt = feed.plan_entry(entries[0], 'b', seen)
    assert state == 'block' and 'run 1 not in the load snapshot' in txt
    # Without the snapshot check (the old behaviour) the walk skips X and starts Y.
    assert feed.plan_entry(entries[0], 'b')[0] == 'skip'


def test_park_in_the_snapshot_is_skipped(monkeypatch):
    # X live when the load was taken (its jobs counted): later parks may start.
    runs = {'x' * 40: {'id': 1, 'status': 'in_progress', 'run_attempt': 2, 'event': 'push', 'head_sha': 'x' * 40},
            'y' * 40: {'id': 2, 'status': 'completed', 'run_attempt': 1, 'event': 'push', 'head_sha': 'y' * 40}}
    jobs = {1: listed(4)}
    gh = fake(monkeypatch, runs, jobs)
    monkeypatch.setattr(feed, 'timeouts_at', lambda sha: {f'j{i}': 3600 for i in range(4)})
    load, n, feeders, newer, seen = feed.load_hours()
    assert n == 4 and seen == {1: 4}
    assert feed.plan_entry({'park': 'x' * 40}, 'b', seen)[0] == 'skip'
    blocked, started = feed.walk([{'park': 'x' * 40}, {'park': 'y' * 40}], 'b', 320, load, n, seen, dry=False)
    assert blocked is None and started and gh.posts == ['repos/djradnad/buildermentSim/actions/runs/2/rerun']


def test_park_listed_after_the_snapshot_blocks(monkeypatch):
    # X live at the snapshot but its plan still running (no matrix jobs listed, so none counted);
    # by the walk its jobs are listed: later parks wait.
    runs = {'x' * 40: {'id': 1, 'status': 'in_progress', 'run_attempt': 2, 'event': 'push', 'head_sha': 'x' * 40},
            'y' * 40: {'id': 2, 'status': 'completed', 'run_attempt': 1, 'event': 'push', 'head_sha': 'y' * 40}}
    jobs = {1: [{'name': 'plan', 'status': 'in_progress', 'conclusion': None}]}
    gh = fake(monkeypatch, runs, jobs)
    load, n, feeders, newer, seen = feed.load_hours()
    assert n == 0 and seen == {1: 0}
    jobs[1] = listed(4)
    blocked, started = feed.walk([{'park': 'x' * 40}, {'park': 'y' * 40}], 'b', 320, load, n, seen, dry=False)
    assert blocked == {'park': 'x' * 40} and not started and gh.posts == []


def test_live_run_without_matrix_jobs_is_in_the_snapshot(monkeypatch):
    # A run with no live matrix jobs (only its plan, or its feed) still counts as seen.
    runs = {'x' * 40: {'id': 1, 'status': 'in_progress', 'run_attempt': 1, 'event': 'push', 'head_sha': 'x' * 40}}
    fake(monkeypatch, runs, {1: [{'name': 'plan', 'status': 'in_progress', 'conclusion': None}]})
    load, n, feeders, newer, seen = feed.load_hours()
    assert n == 0 and seen == {1: 0}


def test_refresh_site(monkeypatch):
    """dispatches only when the newest site run is over 3 h old; never raises"""
    from datetime import datetime, timedelta, timezone
    calls = []

    def runner(age_h, bad=False):
        def run(cmd, **kw):
            calls.append(cmd)
            t = (datetime.now(timezone.utc) - timedelta(hours=age_h)).strftime('%Y-%m-%dT%H:%M:%SZ')
            out = 'oops' if bad else '{"workflow_runs": [{"created_at": "%s"}]}' % t
            return type('P', (), {'stdout': out, 'stderr': '', 'returncode': 0})()
        return run
    for age, bad, want, n in ((1, False, False, 1), (4, False, True, 2), (4, True, False, 1)):
        calls.clear()
        monkeypatch.setattr(feed.subprocess, 'run', runner(age, bad))
        assert feed.refresh_site() is want and len(calls) == n
    assert all('ref=main' in c for c in calls if 'POST' in c)


if __name__ == '__main__':
    import pytest
    sys.exit(pytest.main([__file__, '-q']))


def test_bench_job_counts_every_run():
    """abbench runs every spec x seed x config back to back, each up to the job's timeout"""
    j = {'solver': 'bench', 'spec': 'a.json', 'timeout': 4800,
         'args': "--seeds 1 --configs 'base=--storage;c1=--storage --c1'"}
    assert feed.job_seconds(j) == 2 * 4800
    j = {'solver': 'bench', 'spec': 'a.json b.json', 'timeout': 600, 'args': "--seeds 1,2,3 --configs 'base=;inproc=--inproc'"}
    assert feed.job_seconds(j) == 2 * 3 * 2 * 600
    assert feed.job_seconds({'solver': 'bench', 'spec': 'a.json', 'timeout': 100, 'args': ''}) == 200
    assert feed.job_seconds({'solver': 'own', 'spec': 'a.json', 'timeout': 100, 'args': '--c1'}) == 100
