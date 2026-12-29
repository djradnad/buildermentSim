"""tools/autopub/collect.py on a fake Actions API with real 4:4 4x13 logs (no network).

Run with: python -m pytest tests/test_autopub.py
tests/data_autopub holds two job logs of run 52264917085 (park b929685): option 2,7 (the one with layouts) and 0,0
(none). A box built from two of its 50 options must be "Not a complete list"."""
import json
import os
import shutil
import sys

import pytest

R = os.path.join(os.path.dirname(__file__), '..')
sys.path.insert(0, os.path.join(R, 'tools', 'autopub'))
import collect  # noqa: E402

DATA = os.path.join(os.path.dirname(__file__), 'data_autopub')
SHA = 'b929685a5bd48671b176176af016ea9dc5ba4109'
BOX = dict(n=4, W=4, H=13, prefix='all44_4x13_', args='--all --storage --necessity',
           name='4:4 4x13, side-by-side ports', what='4:4 layouts in a 4x13 box (test).')


def fake(monkeypatch, opts, fail=False, edit=None):
    jobs = [dict(id=100 + k, name='run (all44_4x13_%s, own, spec, 20000, --all)' % o, status='completed',
                 conclusion='success', completed_at='2026-12-28T10:%02d:00Z' % k) for k, o in enumerate(opts)]

    def gh(path, raw=False, tries=3):
        if fail:
            raise RuntimeError('rate limited')
        if '/runs?head_sha=' in path:
            return {'workflow_runs': [dict(id=7, name='longrun', run_attempt=2, head_sha=SHA)]}
        if path.endswith('page=1') and '/runs/7/jobs' in path:
            return {'jobs': jobs}
        if '/jobs/' in path and path.endswith('/logs'):
            o = opts[int(path.split('/jobs/')[1].split('/')[0]) - 100]
            t = open(os.path.join(DATA, 'all44_4x13_%s.txt' % o)).read()
            return edit(o, t) if edit else t
        raise AssertionError(path)
    monkeypatch.setattr(collect, 'gh', gh)


def site(tmp_path, **extra):
    s = tmp_path / 'site'
    (s / 'solves').mkdir(parents=True)
    (s / 'solves' / 'index.json').write_text('[{"name": "x", "file": "33_10x4.json"}]')
    (s / 'solves' / '33_10x4.json').write_text('{}')
    src = tmp_path / 'src.json'
    src.write_text(json.dumps(dict(repo='o/r', parks=[SHA], boxes=[dict(BOX, **extra.pop('box', {}))], **extra)))
    return str(src), str(tmp_path / 'cache'), str(s)


def auto(out):
    p = os.path.join(out, 'solves', 'auto_44_4x13.json')
    return json.load(open(p)) if os.path.exists(p) else None


def test_partial_box_is_not_a_complete_list(monkeypatch, tmp_path):
    fake(monkeypatch, ['2_7', '0_0'])
    src, cache, out = site(tmp_path)
    assert collect.main(src, cache, out) == 0
    idx = json.load(open(os.path.join(out, 'solves', 'index.json')))
    assert idx[0]['file'] == 'auto_44_4x13.json' and idx[0]['section'] == 'auto' and idx[1]['file'] == '33_10x4.json'
    s = auto(out)
    assert s['note'].startswith('Not a complete list') and 'port options done 2 of 50' in s['note']
    assert 'not run yet: 0,1' in s['note'] and 'timed out' not in s['note'] and 'not reviewed by hand' in s['note']
    assert s['solves']
    # the same job list again: the cached set is used
    assert collect.main(src, cache, out) == 0


def test_signed_set_wins(monkeypatch, tmp_path):
    fake(monkeypatch, ['2_7'])
    src, cache, out = site(tmp_path)
    json.dump([{'name': 'signed', 'file': '44_4x13.json'}], open(os.path.join(out, 'solves', 'index.json'), 'w'))
    assert collect.main(src, cache, out) == 0
    assert auto(out) is None


def test_api_error_fails(monkeypatch, tmp_path):
    fake(monkeypatch, ['2_7'], fail=True)
    src, cache, out = site(tmp_path)
    with pytest.raises(RuntimeError):
        collect.main(src, cache, out)


def test_cut_log_is_not_alldone(monkeypatch, tmp_path):
    fake(monkeypatch, ['2_7', '0_0'], edit=lambda o, t: t + '\n##[warning]out.txt is 2500000 bytes, cut at 2000000\n'
         if o == '0_0' else t)
    src, cache, out = site(tmp_path)
    assert collect.main(src, cache, out) == 0
    assert 'timed out: 0,0' in auto(out)['note'] and 'log cut at 2 MB' in auto(out)['note']


def test_log_of_another_commit_or_other_args_is_left_out(monkeypatch, tmp_path):
    fake(monkeypatch, ['2_7', '0_0'], edit=lambda o, t: t.replace(SHA, 'f' * 40) if o == '0_0' else t)
    src, cache, out = site(tmp_path)
    assert collect.main(src, cache, out) == 0
    assert 'not run yet: 0,0' in auto(out)['note']
    fake(monkeypatch, ['2_7'])
    src, cache, out = site(tmp_path / 'b', box=dict(args='--all --necessity'))
    assert collect.main(src, cache, out) == 0
    assert auto(out) is None


def test_contradiction_is_not_published(monkeypatch, tmp_path, capsys):
    fake(monkeypatch, ['2_7'])
    src, cache, out = site(tmp_path, infeasible=[[4, 4, 13]])
    assert collect.main(src, cache, out) == 0
    assert auto(out) is None and '::error::' in capsys.readouterr().out


def test_old_nonstorage_claims_are_not_used(monkeypatch, tmp_path):
    fake(monkeypatch, ['2_7'])
    src, cache, out = site(tmp_path, old_nonstorage_claims={'note': 'x', 'boxes': [[4, 4, 13]]})
    assert collect.main(src, cache, out) == 0
    assert auto(out) is not None


def test_cached_set_is_reused_until_the_code_changes(monkeypatch, tmp_path):
    fake(monkeypatch, ['2_7', '0_0'])
    src, cache, out = site(tmp_path)
    calls = []
    run = collect.subprocess.run

    def counting(cmd, *a, **k):
        calls.append(cmd)
        return run(cmd, *a, **k)
    monkeypatch.setattr(collect.subprocess, 'run', counting)
    assert collect.main(src, cache, out) == 0
    first = auto(out)
    assert calls
    calls.clear()
    assert collect.main(src, cache, out) == 0        # nothing changed: the cached set, no allsol run
    assert calls == [] and auto(out) == first
    monkeypatch.setattr(collect, 'code_hash', lambda: 'changed')
    assert collect.main(src, cache, out) == 0        # the code hash changed: rebuilt
    assert calls and auto(out)['solves'] == first['solves']


def test_valid_needs_n_ports_on_distinct_rows():
    e = dict(grid=['B1B1', 'B1B1'], ins=[[1, 0, 1], [1, 1, 1]], outs=[[0, 0, 1], [0, 1, 1]])
    assert collect.valid(e, 2, 2, 2)
    assert not collect.valid(dict(e, ins=[[1, 0, 1], [1, 0, 1]]), 2, 2, 2)
    assert not collect.valid(dict(e, outs=[[0, 0, 1]]), 2, 2, 2)
    assert not collect.valid(e, 3, 2, 2)


def pick_step():
    """the run script of the workflow's "Pick the folder to deploy" step"""
    import yaml
    wf = yaml.safe_load(open(os.path.join(R, '.github', 'workflows', 'pages.yml')))
    return next(s for s in wf['jobs']['collect']['steps'] if s.get('id') == 'pick')['run']


@pytest.mark.parametrize('outcome,want', [('success', 'site_out'), ('failure', 'site'), ('cancelled', 'site')])
def test_pick_deploys_site_out_only_after_success(tmp_path, outcome, want):
    import subprocess
    (tmp_path / 'site_out').mkdir()                  # a half-written site_out, as after a timeout
    o = tmp_path / 'gh_out'
    subprocess.run(['bash', '-e', '-c', pick_step()], cwd=tmp_path, check=True,
                   env=dict(os.environ, OUTCOME=outcome, GITHUB_OUTPUT=str(o)))
    assert o.read_text().strip() == 'dir=' + want


def test_gh_coloured_log(monkeypatch):
    """a newer gh refuses a log with escape sequences: the call is repeated with its flag, only for raw reads"""
    calls = []

    def run(cmd, **kw):
        calls.append(cmd)
        ok = '--allow-escape-sequences' in cmd
        return type('P', (), {'returncode': 0 if ok else 1, 'stdout': 'LOG' if ok else '',
                              'stderr': '' if ok else 'pass --allow-escape-sequences to output it anyway'})()
    monkeypatch.setattr(collect.subprocess, 'run', run)
    assert collect.gh('x/logs', raw=True) == 'LOG' and len(calls) == 2
