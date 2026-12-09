// The game's entry (frames-modules.html): every check it makes is on the
// frame's strip and posted to the page that holds it.
import { name, Engine } from 'engine';
import { bump } from 'tally';
import { bump as bumpAgain } from 'tally-again';

const strip = document.getElementById('strip');
const checks = [];
function check(label, ok) {
    checks.push([label, ok]);
    const passed = checks.filter(c => c[1]).length;
    const said = checks.map(c => (c[1] ? '+' : '-') + c[0]).join(' ');
    strip.textContent = 'frame modules ' + passed + '/' + checks.length + '  ' + said;
    parent.postMessage({game: 'modules', checks: passed + '/' + checks.length, ok: passed === checks.length, said},
                       '*');
}

check('origin', new URL(import.meta.url).origin === location.origin);
check('meta', import.meta.url === location.origin + '/frames-modules-game.js');
check('map', name === 'engine');
bump();
check('counter', bumpAgain() === 2);

// A top-level await: nothing below runs until the levels arrive.
const levels = await (await fetch('frames-modules-levels.json')).json();
check('await', Array.isArray(levels) && levels.length === 2);

const engine = new Engine(document.getElementById('board'), levels[0]);
engine.cleared = async () => {
    const second = await import('./frames-modules-level2.js');
    check('import()', second.level.name === levels[1].name);
    engine.load(second.level);
    parent.postMessage({game: 'modules', level: 2}, '*');
};
engine.start();
