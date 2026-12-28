#!/usr/bin/env python3
"""Multiplayer as a player reaches it: two PC programs, each driven only by a pad script (no MP5_NET_ROLE hook), go from the title to the mode wheel, choose
Party Mode or Mini-Game Mode, answer "How do you want to play?", make or join a room, play, come back to the menu and do it again.  The link is the one the
pages open: the VLink transport (Same Wi-Fi, Nearby) or the online transport against the local fake of the service with its STUN / TURN simulator.

  menu_run.py <exe> <outdir> <case> [...]      cases: wifi wifi_mg nearby online online_relay online_mg online_hostleaves
  --time S     limit per case (default 520: one queue entry)      --turns N  length of the party (default 1)

A case passes when both programs left by themselves (the script's quit), every session's per-frame digests are equal, the log marks were reached, and no
program aborted.  Nearby on a PC: the pages, the hub and the lobby are the player's; the radio is not (run_nearby.py runs vlink_vita.cpp on a simulated one)."""
import argparse, os, random, re, shutil, subprocess, sys, time, urllib.request
HERE = os.path.dirname(os.path.abspath(__file__))
ap = argparse.ArgumentParser()
ap.add_argument('exe'); ap.add_argument('out'); ap.add_argument('cases', nargs='+')
ap.add_argument('--time', type=int, default=520); ap.add_argument('--turns', type=int, default=1)
ap.add_argument('--repo', default='/build/online/mp4-online'); ap.add_argument('--ip', default='192.0.2.2')
a = ap.parse_args()

BOOT = "wait 150\nmash_until modeseldll START+A every 40 timeout 6000\n"
def wheel(entry):
    s = "mash_to_state modewheel any A every 40 timeout 12000\nwait 60\n"
    for i in range(entry): s += f"stick 70 0 8\nwait 40\nwait_state modewheel {i + 1} timeout 1200\n"
    return s
def way(n): return "press A\nwait_state way 0 timeout 1200\nwait 20\n" + "press DOWN\nwait 12\n" * n + f"wait_state way {n} timeout 300\npress A\n"
WIFI, ONLINE, NEARBY, SETTINGS = 1, 2, 3, 4      # the order of the page's lines

def host_lan(n): return way(n) + "wait_state hub_sel 0 timeout 3000\nwait 30\nlog MARK rooms\npress A\nwait_state lobby 1 timeout 1200\nlog MARK hosting\n"
START = "wait_state lobby_go 2 timeout 12000\nwait 90\nlog MARK start\npress A\n"
JOIN1 = "wait_state hub_rooms 1 timeout 9000\nwait_state hub_sel -1 timeout 300\nwait 30\npress A\nwait_state lobby 2 timeout 3000\nlog MARK joined\n"
READY = "wait 90\npress A\nwait_state lobby_ready 1 timeout 600\nlog MARK ready\n"
LEAVE = "wait 60\npress B\nlog MARK left lobby\nwait 60\n"
PARTY = "wait_ovl mentDll timeout 9000\nlog MARK party setup\nwait 200\nmash_until w0 A every 30 timeout 20000\nlog MARK board\nauto_until mstory3Dll timeout 200000\nlog MARK results\n"
MINI = "wait_ovl mgmodedll timeout 9000\nlog MARK mini-game mode\nwait 200\nmash_until m4 A,A,A,START every 40 timeout 12000\nlog MARK minigame\nwait 1500\n"
# the winner's show wants A from a human winner; the results page: A opens the details, START leaves
BACK = "mash_to_state results 1 A every 60 timeout 20000\nmash_until modeseldll START every 60 timeout 20000\nmash_to_state modewheel any A every 40 timeout 20000\nlog MARK back at the menu\nwait 60\n"

def online_main(): return ("mash_to_state o_register 1 A every 60 timeout 3000\nwait 30\npress DOWN\nwait 12\nwait_state o_sel 1 timeout 300\npress A\nwait 60\n"
            "wait_state o_register 1 timeout 600\npress UP\nwait 12\nwait_state o_sel 0 timeout 300\npress A\nmash_to_state o_main 1 A every 60 timeout 9000\nlog MARK online menu\nwait 60\n")
def online_host():
    # Create a Room (third line), Public (second line there), Create Room (fifth)
    return (way(ONLINE) + online_main() + "press DOWN\nwait 12\npress DOWN\nwait 12\nwait_state o_sel 2 timeout 300\npress A\nwait_state o_create 1 timeout 600\nwait 20\n"
            "press DOWN\nwait 12\npress LEFT\nwait 12\npress DOWN\nwait 12\npress DOWN\nwait 12\npress DOWN\nwait 12\nwait_state o_sel 4 timeout 300\npress A\n"
            "wait_state o_room_host 1 timeout 3000\nlog MARK room\nwait 60\npress A\nwait_state lobby any timeout 6000\nlog MARK hosting\n")
def online_join(n=2):
    return (way(ONLINE) + online_main() + "press DOWN\nwait 12\nwait_state o_sel 1 timeout 300\npress A\nwait_state o_rooms 1 timeout 600\nwait 200\n"
            "repeat 12\npress_unless lobby %d X\nwait 150\npress_unless lobby %d A\nwait 400\nend\nwait_state lobby %d timeout 3000\nlog MARK joined\n" % (n, n, n))
RELAY = "press A\nwait_state way 0 timeout 1200\nwait 20\n" + "press DOWN\nwait 12\n" * 4 + "wait_state way 4 timeout 300\npress A\nwait_state netset 0 timeout 600\nwait 20\npress DOWN\nwait 20\nwait_state netset 1 timeout 300\npress RIGHT\nwait 30\nlog MARK relay only set\npress B\nwait_state way 4 timeout 600\nwait 20\npress B\nwait_state modewheel any timeout 1200\nwait 30\n"

def pads(case):
    if case in ('wifi', 'nearby'):
        w = WIFI if case == 'wifi' else NEARBY
        h = BOOT + wheel(0) + host_lan(w) + START + PARTY + BACK
        g = BOOT + wheel(0) + way(w) + JOIN1 + LEAVE + JOIN1 + READY + PARTY + BACK
        if case == 'wifi':     # and once more from the menu: the same programs, a second session
            h += wheel(2) + host_lan(w) + START + MINI
            g += wheel(2) + way(w) + JOIN1 + READY + MINI
        return h, g
    if case == 'wifi_mg':
        return BOOT + wheel(2) + host_lan(WIFI) + START + MINI, BOOT + wheel(2) + way(WIFI) + JOIN1 + READY + MINI
    if case == 'online_hostleaves':      # three in the lobby, the host leaves: the next one in the room hosts, the other says Ready again, and they play
        b = BOOT + wheel(2)
        three = "wait_state lobby 3 timeout 90000\n"
        return (b + online_host() + three + "wait 16000\nlog MARK host leaves\npress B\nwait_state lobby_box 1 timeout 300\nwait 30\npress A\nlog MARK left lobby\n" + "wait 20000\n",   # (stays long enough for its goodbye to reach the service)
                b + "wait 900\n" + online_join() + three + "wait_state lobby 2 timeout 90000\nlog MARK two left\n" + START + MINI,
                b + "wait 15000\n" + online_join(3) + "wait_state lobby 2 timeout 60000\nlog MARK two left\n" + READY + MINI)
    r = RELAY if case == 'online_relay' else ''
    e, body = (2, MINI) if case == 'online_mg' else (0, PARTY + BACK)
    return BOOT + wheel(e) + r + online_host() + START + body, BOOT + wheel(e) + r + "wait 900\n" + online_join() + READY + body

def sessions(path):
    """the digest log cut at every restart of the frame count"""
    out = []
    try: L = open(path).read().split('\n')[:-1]
    except OSError: return out
    for l in L:
        if l.startswith('0 ') or not out: out.append([])
        out[-1].append(l)
    return out

def run(case):
    out = os.path.join(os.path.abspath(a.out), case); shutil.rmtree(out, ignore_errors=True); os.makedirs(out)
    base = random.randint(20000, 30000) // 16 * 16
    procs, cons = [], []
    P = pads(case); N = len(P); play = [0, 1] if N == 2 else [1, 2]      # the consoles that play in the end
    env0 = dict(os.environ, NO_PROXY='*', no_proxy='*', MP5_DISC=os.environ.get('MP5_DISC', '/build/disc/mp4'), MP5_TEST_TURNS=str(a.turns))
    for k in list(env0):
        if k.startswith('MP5_NET_') or k.startswith('MLH_'): del env0[k]
    try:
        if case.startswith('online'):
            sp, tp = base + 2, base + 3
            e = dict(env0, TURN_STUB_URLS=f'turn:{a.ip}:{tp}?transport=udp', TURN_STUB_SECRET='mp5secret')
            procs.append(subprocess.Popen(['node', 'fake/server.mjs', '--http-port', str(base), '--https-port', str(base + 1)], cwd=a.repo, env=e, stdout=open(f'{out}/fake.out', 'w'), stderr=subprocess.STDOUT))
            procs.append(subprocess.Popen([sys.executable, f'{HERE}/../online_netsim.py', '--ip', a.ip, '--stun-port', str(sp), '--turn-port', str(tp), '--secret', 'mp5secret', '--log', f'{out}/netsim.log'], env=e, stdout=open(f'{out}/netsim.out', 'w'), stderr=subprocess.STDOUT))
            for _ in range(100):
                try: urllib.request.build_opener(urllib.request.ProxyHandler({})).open(f'http://127.0.0.1:{base}/v1/time', timeout=1).read(); break
                except Exception: time.sleep(0.2)
            env0.update(MP5SVC_URL=f'http://127.0.0.1:{base}', MLH_NET_STUN=f'{a.ip}:{sp}', MLH_NET_LOCAL_IP=a.ip, MLH_NET_TURN_ADDR=f'{a.ip}:{tp}', MP5_ONLINE_TRACE='1')
        for i, p in enumerate(P):
            d = f'{out}/net{i}'; s = f'{out}/save{i}'; os.makedirs(d); os.makedirs(s)
            open(f'{out}/c{i}.pad', 'w').write(p + 'wait 30\nlog MARK done\nquit\n')
            e = dict(env0, MP5_NET_DIR=d, MP5_ONLINE_DIR=d, MP5_NET_SESSION_SAVE=f'{out}/session{i}.sav', MP5NET_CK_LOG=f'{out}/c{i}.ck', MP5_PAD_SEED=str(i),
                     MLH_NET_PORT=str(base + 10 + i), MLH_LINK_PORT=str(base + 6 + i), MLH_LINK_BCAST=f'127.0.0.1:{base + 6},127.0.0.1:{base + 7}',
                     MLH_LINK_VIP=f'10.7.0.{i + 1}', MLH_KEYBOARD_NAME=('KIRA', 'RIO', 'MOMO')[i], HOME=d)
            cons.append(subprocess.Popen([os.path.abspath(a.exe), '--frames', '400000', '--pad-script', f'{out}/c{i}.pad', '--save-dir', s], cwd=out, env=e, stdout=open(f'{out}/c{i}.log', 'w'), stderr=subprocess.STDOUT))
        end = time.time() + a.time
        def missed():                               # a wait that ran out: the rest of the script means nothing
            for i in range(N):
                t = open(f'{out}/c{i}.log', errors='replace').read()
                if re.search(r'\[pad\].*TIMEOUT', t): return True
            return False
        while time.time() < end and any(c.poll() is None for c in cons) and not missed(): time.sleep(1)
        codes = [c.poll() for c in cons]
    finally:
        for p in cons + procs:                      # only what this case started
            if p.poll() is None: p.kill()
            p.wait()
    bad, S = [], [sessions(f'{out}/c{i}.ck') for i in play]
    want = 2 if case == 'wifi' else 1
    for i in range(N):
        t = open(f'{out}/c{i}.log', errors='replace').read()
        if codes[i] != 0: bad.append(f'console {i}: ' + ('still running at the time limit' if codes[i] is None else f'exit code {codes[i]}'))
        marks = re.findall(r'MARK ([^\n]*)', t)
        if not marks or marks[-1] != 'done': bad.append(f'console {i}: last mark: {marks[-1] if marks else "none"}')
        m = re.search(r'\[pad\].*TIMEOUT.*|.*(begin barrier failed|assert|Abort|SIGSEGV).*', t)
        if m: bad.append(f'console {i}: {m.group(0)[:160]}')
    if len(S[0]) != len(S[1]) or len(S[0]) < want: bad.append(f'sessions: {len(S[0])} and {len(S[1])}, wanted {want}')
    for n, (x, y) in enumerate(zip(*S)):
        k = min(len(x), len(y)); d = [j for j in range(k) if x[j] != y[j]]
        if d: bad.append(f'session {n + 1}: digests differ first at frame {x[d[0]].split()[0]}')
        if k < 500: bad.append(f'session {n + 1}: only {k} frames in common')
    print(('PASS ' if not bad else 'FAIL ') + case, 'exit', codes, 'frames per session', [(len(x), len(y)) for x, y in zip(*S)], flush=True)
    for b in bad: print('   ', b, flush=True)
    return not bad

ok = [run(c) for c in a.cases]
sys.exit(0 if all(ok) else 1)
