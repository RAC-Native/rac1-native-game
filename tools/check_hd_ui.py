"""Compare the paired RAC1 HUD and menu captures described in docs/hd-ui.md."""
from argparse import ArgumentParser
from pathlib import Path


def shot(folder, frame):
    path = folder / f"shot_{frame}.ppm"
    with path.open('rb') as f:
        assert f.readline().strip() == b'P6', path
        w, h = map(int, f.readline().split())
        assert f.readline().strip() == b'255', path
        data = f.read()
    assert len(data) == w * h * 3 and max(data) > 160, path
    return w, h, data


def check(old_hud, hud, old_grid, grid):
    w, h, before = shot(old_hud, 265)
    width, height, after = shot(hud, 265)
    assert (w, h) == (width, height) and before != after, 'no change in bolt counter'
    assert before[w * (h // 3) * 3:] == after[w * (h // 3) * 3:], 'scene below HUD changed'
    for f in (310, 421, 470):
        w, h, before = shot(old_grid, f)
        width, height, after = shot(grid, f)
        assert (w, h) == (width, height) and before != after, f'missing UI at {f}'
        # The right-hand preview contains only the controller pictogram at this height.
        if f == 470:
            x = w // 2 + h // 3
            start = (w * (h * 2 // 5) + x) * 3
            assert before[start:start + 3 * h // 7] != after[start:start + 3 * h // 7], 'unchanged controller preview'


if __name__ == '__main__':
    args = ArgumentParser(description=__doc__)
    for name in ('old_hud', 'hud', 'old_grid', 'grid'):
        args.add_argument(name, type=Path)
    check(**vars(args.parse_args()))
    print('Bolt counter, scene, pause labels, Options and Controls preview passed')
