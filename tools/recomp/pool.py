"""A pool of worker processes. Python for Android has no multiprocessing (Android has no sem_open), but it can fork: ForkPool does what genimage.py
needs of mp.Pool with a socket per worker."""
import os, pickle, selectors, socket, struct, sys, traceback


def _send(s, x):
    b = pickle.dumps(x, 5); s.sendall(struct.pack("<Q", len(b)) + b)


def _exactly(s, n):
    b = bytearray(n); v = memoryview(b); k = 0
    while k < n:
        g = s.recv_into(v[k:])
        if not g: raise EOFError
        k += g
    return b


def _receive(s): return pickle.loads(_exactly(s, struct.unpack("<Q", _exactly(s, 8))[0]))


class ForkPool:
    def __init__(self, procs, init, args):
        self.workers, self.pids = [], []
        sys.stdout.flush(); sys.stderr.flush()
        for _ in range(procs):
            mine, its = socket.socketpair(); pid = os.fork()
            if not pid:
                code = 0
                try:
                    mine.close()
                    for w in self.workers: w.close()
                    init(*args)
                    while (job := _receive(its)) is not None:
                        try: r = (True, job[0](job[1]))
                        except BaseException: r = (False, traceback.format_exc())
                        _send(its, r)
                except EOFError: pass
                except BaseException: traceback.print_exc(); code = 1
                finally: sys.stderr.flush(); os._exit(code)
            its.close(); self.workers.append(mine); self.pids.append(pid)

    def __enter__(self): return self

    def __exit__(self, *_):
        for w in self.workers:
            try: _send(w, None)
            except OSError: pass
            w.close()
        for p in self.pids: os.waitpid(p, 0)

    def imap_unordered(self, fn, jobs):
        jobs, sel, busy = iter(jobs), selectors.DefaultSelector(), 0
        def give(w):
            for j in jobs: _send(w, (fn, j)); return 1
            sel.unregister(w); return 0
        for w in self.workers: sel.register(w, selectors.EVENT_READ); busy += give(w)
        while busy:
            for key, _ in sel.select():
                try: ok, r = _receive(key.fileobj)
                except EOFError: raise RuntimeError("a worker died, probably for lack of memory") from None
                if not ok: raise RuntimeError(r)
                busy += give(key.fileobj) - 1
                yield r


def make(procs, init, args):
    try:
        import _multiprocessing  # noqa: F401
        import multiprocessing as mp
        return mp.Pool(procs, init, args)
    except ImportError: return ForkPool(procs, init, args)
