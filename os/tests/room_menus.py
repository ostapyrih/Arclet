"""Drive game-owned menus against disposable local Network with registered SDK examples."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import json
import tempfile
from unittest.mock import patch
from online_match import account, match, base


def run(game):
    meta=json.loads((match.ROOT/'build/toolchain/sdk/sdk/examples'/game/'game.json').read_text())
    world=game=='pixel-yard'
    users=[account() for _ in range(1 if world else 2)]
    events=[]
    api=match.api
    def trace(base,op,data):
        reply=api(base,op,data)
        events.append(data['action'])
        return reply
    def player(i):
        with tempfile.TemporaryDirectory() as tmp:
            keys=Path(tmp)/'keys'
            script='5 UP\n8 -\n' if game=='tap-race' else ''
            script+=''.join(f'{n} A\n{n+2} -\n' for n in (20,110,135,160))
            keys.write_text(script)
            return match.sessions(base,users[i],meta,['--realtime','--frames','195','--input',str(keys)])
    with patch.object(match,'api',trace), ThreadPoolExecutor(max_workers=len(users)) as pool:
        assert all(status==0 for status in pool.map(player,range(len(users))))
    if world:
        assert 'worldJoin' in events,events
    else:
        assert events.count('ticket')==2 and events.count('start')==1,events
    print('ok',game,events,flush=True)


if __name__=='__main__':
    for game in ('online-race','pixel-yard','tap-race'):
        run(game)
