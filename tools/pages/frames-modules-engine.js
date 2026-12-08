// The game's engine (frames-modules.html), what the frame's import map
// names `engine`. A paddle at the foot of the board catches blocks that
// fall one at a time; each press of an arrow key, or of a and d (QEMU's
// PS/2 keyboard sends no arrow a page hears), moves it a step, and the
// first press starts the level. A level's blocks fall at fixed places, in order,
// and a missed block falls again at the same place, so a level is played
// the same way every time. `cleared` is called once when a level's goal
// is met; `load` starts the next.
export const name = 'engine';

const STEP = 30;
const PLACES = [330, 90, 210, 150, 270];

export class Engine {
    constructor(canvas, level) {
        this.ctx = canvas.getContext('2d');
        this.w = canvas.width;
        this.h = canvas.height;
        this.cleared = null;
        this.load(level);
        document.addEventListener('keydown', e => this.key(e));
    }

    load(level) {
        this.level = level;
        this.x = this.w / 2;
        this.caught = 0;
        this.missed = 0;
        this.place = 0;
        this.playing = false;
        this.done = false;
        this.drop();
        this.draw();
    }

    drop() {
        this.bx = PLACES[this.place % PLACES.length];
        this.by = 0;
    }

    key(e) {
        const k = e.key || '';
        let dx = 0;
        if (k === 'ArrowLeft' || k === 'a') dx = -STEP;
        else if (k === 'ArrowRight' || k === 'd') dx = STEP;
        else return;
        e.preventDefault();
        const half = this.level.paddle / 2;
        this.x = Math.max(half, Math.min(this.w - half, this.x + dx));
        this.playing = true;
        this.draw();
    }

    start() {
        let last = null;
        const tick = now => {
            const dt = last === null ? 0 : Math.min(100, now - last);
            last = now;
            if (this.playing && !this.done) this.fall(dt);
            this.draw();
            requestAnimationFrame(tick);
        };
        requestAnimationFrame(tick);
    }

    fall(dt) {
        this.by += this.level.speed * dt / 16;
        if (this.by < this.h - 30) return;
        if (Math.abs(this.bx - this.x) <= this.level.paddle / 2) {
            this.caught++;
            this.place++;
        } else {
            this.missed++;
        }
        this.drop();
        if (this.caught >= this.level.goal) {
            this.done = true;
            if (this.cleared) this.cleared();
        }
    }

    draw() {
        const c = this.ctx;
        c.fillStyle = '#1d2430';
        c.fillRect(0, 0, this.w, this.h);
        c.fillStyle = this.level.color;
        c.fillRect(this.bx - 12, this.by, 24, 24);
        c.fillStyle = '#e8e2d4';
        c.fillRect(this.x - this.level.paddle / 2, this.h - 18, this.level.paddle, 10);
        c.font = '14px monospace';
        const state = this.done ? 'cleared' : this.playing ? 'playing' : 'press an arrow, or a or d';
        c.fillText('level ' + this.level.name + '  caught ' + this.caught + '/' + this.level.goal +
                   '  missed ' + this.missed, 8, 18);
        c.fillText(state, 8, 36);
    }
}
