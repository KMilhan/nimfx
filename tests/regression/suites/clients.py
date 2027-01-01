"""The cases of clients.sh. Usage: clients.py RESULTS_DIR SESSION_DIR"""
import contextlib
import os
import queue
import re
import signal
import socket
import struct
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

RESULTS, SESSION = map(Path, sys.argv[1:3])
SOCKET = Path(os.environ['XDG_RUNTIME_DIR'], 'nimfx', 'socket')
# A program may wait this long for a daemon that hangs, and only once.
DEADLINE_MS = 2500
# Longer than a key takes on a slow machine, and well below every timeout.
PROMPT_MS = 400

failures = 0


def check(name, passed, detail=''):
    global failures
    failures += not passed
    print(f'{"PASS" if passed else "FAIL"} clients: {name}' +
          (f': {detail}' if detail and not passed else ''), flush=True)


def wait_until(condition, seconds=10):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if condition():
            return True
        time.sleep(0.02)
    return False


def set_option(schema, key, value):
    subprocess.run(['gsettings', 'set', schema, key, value], check=True)


class Program:
    """A running nimfx-im-probe."""

    def __init__(self, name, *commands):
        self.name = name
        self.lines = []
        self.arrived = queue.Queue()
        self.errors = RESULTS / f'program-{name}-stderr.log'
        with self.errors.open('w', encoding='utf-8') as errors:
            self.process = subprocess.Popen(
                ['nimfx-im-probe'], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                stderr=errors, text=True, bufsize=1)
        self.reader = threading.Thread(target=self._read, daemon=True)
        self.reader.start()
        self.start_ms = self.wait_done('start', 20)
        for command in commands:
            self.run(command)

    def _read(self):
        try:
            with (RESULTS / f'program-{self.name}.log').open('a', encoding='utf-8') as log:
                for line in self.process.stdout:
                    log.write(line)
                    log.flush()
                    self.arrived.put(line.rstrip('\n'))
        finally:
            self.arrived.put(None)

    def send(self, command):
        self.process.stdin.write(command + '\n')

    def wait_done(self, command, seconds):
        """Returns the milliseconds that the command took, or None."""
        end = time.monotonic() + seconds
        while (left := end - time.monotonic()) > 0:
            try:
                line = self.arrived.get(timeout=left)
            except queue.Empty:
                return None
            if line is None:
                return None
            if match := re.fullmatch(rf'done {re.escape(command)} (\d+)', line):
                return int(match[1])
            self.lines.append(line)
        return None

    def run(self, command, seconds=30):
        self.send(command)
        return self.wait_done(command.split()[0], seconds)

    def text(self):
        self.run('text')
        return [line for line in self.lines if line.startswith('text ')][-1][5:]

    def last_preedit(self):
        found = [line for line in self.lines if line.startswith('preedit ')]
        return found[-1][8:] if found else ''

    def compose(self, keys='g k s'):
        """Returns the preedit after these keys, which is empty in English."""
        self.lines.clear()
        self.run(f'key {keys}')
        preedit = self.last_preedit()
        self.run('reset')
        return preedit

    def close(self):
        if self.process.poll() is None:
            self.send('quit')
            try:
                self.process.wait(10)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()
        self.process.stdin.close()
        self.reader.join(5)
        if self.reader.is_alive():
            raise TimeoutError(f'{self.name}: stdout is still open after exit')
        self.process.stdout.close()


@contextlib.contextmanager
def daemon(name, **environment):
    log = RESULTS / f'nimfx-{name}.log'
    with open(log, 'w', encoding='utf-8') as output:
        process = subprocess.Popen(['nimfx', '--debug', '--no-daemon'], stderr=output,
                                   stdout=output, env={**os.environ, **environment})
    if not wait_until(SOCKET.exists) or process.poll() is not None:
        raise SystemExit(f'FAIL clients: the daemon does not start, see {log}')
    time.sleep(0.2)
    try:
        yield process
    finally:
        process.send_signal(signal.SIGCONT)
        process.terminate()
        try:
            check(f'{name}: the daemon stops cleanly', process.wait(10) == 0)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
            check(f'{name}: the daemon stops cleanly', False, 'it had to be killed')
        SOCKET.unlink(missing_ok=True)
        with log.open(encoding='utf-8', errors='replace') as lines:
            critical = [line for line in lines if 'CRITICAL' in line or 'ERROR' in line]
        check(f'{name}: the daemon logs no critical message', not critical,
              ''.join(critical[:3]))


KOREAN = "'nimfx-libhangul'"
JAPANESE = "'nimfx-mozc'"
ENGLISH = "'nimfx-system-keyboard'"


def select_language(engine):
    """The language of the input contexts that start from now on."""
    set_option('org.nimfx.engines', 'default-engine', engine)
    time.sleep(0.3)


def composition():
    """A composition belongs to the program that types it."""
    cases = {
        'another program exits': lambda other: other.send('crash'),
        'another program resets its context': lambda other: other.run('reset'),
        'another program loses the focus late': lambda other: other.run('unfocus'),
        'nothing else happens': lambda other: None,
    }
    with daemon('composition'):
        for name, action in cases.items():
            other = Program('other', 'focus')
            typing = Program('typing', 'focus', 'key g k')
            action(other)
            time.sleep(0.2)
            typing.run('key s space')
            check(f'composition: {name}', typing.text() == '한 ',
                  f'the program got "{typing.text()}"')
            if other.process.poll() is None:
                check(f'composition: {name}: the other program gets no text',
                      other.text() == '', f'it got "{other.text()}"')
            typing.close()
            other.close()


def slow_program():
    """A program that is busy with a commit does not hold up the others."""
    with daemon('slow-program'):
        first = Program('first', 'focus', 'key g k s', 'on-commit 300')
        second = Program('second', 'focus', 'on-commit 2000')
        first.send('key space')
        time.sleep(0.1)
        second.send('key g space')
        first_ms = first.wait_done('key', 20)
        second.wait_done('key', 20)
        check('slow program: the others keep their speed', first_ms < 1000, f'{first_ms} ms')
        first.close()
        second.close()


def handlers():
    """What the handlers of a program may do while it gets text."""
    with daemon('handlers'):
        # Text widgets reset their context when their text changes.
        program = Program('resetting', 'focus', 'on-commit reset', 'key g k s g k space')
        check('handlers: a reset during a commit keeps the next syllable',
              program.text() == '한하 ', f'the program got "{program.text()}"')
        program.close()

        # Forms move the focus when a field is full.
        program = Program('moving', 'focus', 'on-commit unfocus', 'key g k s g k')
        check('handlers: a focus change during a commit keeps the order',
              program.text() == '한하', f'the program got "{program.text()}"')
        program.close()


def surrounding_text():
    """The Hanja key converts the character before the cursor."""
    with daemon('surrounding'):
        program = Program('hanja', 'surrounding 대한', 'focus', 'key Hanja Return')
        check('surrounding text: converts the character before the cursor',
              'delete -1 1' in program.lines and '韓' in program.text(),
              f'the program got {program.lines}')
        program.close()

        program = Program('no-surrounding', 'focus', 'key Hanja g k s space')
        check('surrounding text: a program without it goes on',
              program.text() == '한 ', f'the program got "{program.text()}"')
        program.close()


def stopped_daemon():
    """A daemon that hangs costs one short wait and no text."""
    with daemon('stopped') as process:
        program = Program('waiting', 'focus', 'key g k')
        process.send_signal(signal.SIGSTOP)
        first_ms = program.run('key s', 8)
        check('stopped daemon: a key returns', first_ms is not None and first_ms < DEADLINE_MS,
              f'{first_ms} ms')
        if first_ms is None:
            process.send_signal(signal.SIGCONT)
            program.close()
            return
        next_ms = program.run('key a')
        check('stopped daemon: the next key does not wait', next_ms < PROMPT_MS, f'{next_ms} ms')
        check('stopped daemon: no text is lost', program.text() == '하sa',
              f'the program got "{program.text()}"')

        newcomer = Program('newcomer', 'focus')
        check('stopped daemon: a new program starts', newcomer.start_ms < DEADLINE_MS,
              f'{newcomer.start_ms} ms')
        total_ms = sum(newcomer.run('key a') for _ in range(5))
        check('stopped daemon: a new program waits once', total_ms < DEADLINE_MS + PROMPT_MS,
              f'{total_ms} ms for 5 keys')

        process.send_signal(signal.SIGCONT)
        for running in (program, newcomer):
            time.sleep(0.5)
            running.run('key g k s space')
            check(f'stopped daemon: the {running.name} program composes again',
                  running.text().endswith('한 '), f'it got "{running.text()}"')
            running.close()


def stopped_helper():
    """Mozc runs in its own process. When that hangs, only Japanese waits."""
    helper = SESSION / 'bin' / 'mozc_emacs_helper'
    helper.parent.mkdir(exist_ok=True)
    helper.write_text('''#!/bin/sh
echo '((mozc-emacs-helper . t)(version . "0")(config . ((preedit-method . roman))))'
while read -r event command rest; do
  event=${event#(}
  case "$command" in
    CreateSession*) echo "((emacs-event-id . $event)(emacs-session-id . 7)(output . ()))" ;;
    *) exec sleep 60 ;;
  esac
done
''')
    helper.chmod(0o755)
    with daemon('stopped-helper', PATH=f'{helper.parent}:{os.environ["PATH"]}'):
        select_language(JAPANESE)
        japanese = Program('japanese', 'focus')
        select_language(KOREAN)
        korean = Program('korean', 'focus')
        japanese.send('key a')
        time.sleep(0.2)
        korean_ms = korean.run('key g')
        check('stopped helper: Korean does not wait for Mozc', korean_ms < PROMPT_MS,
              f'{korean_ms} ms')
        japanese_ms = japanese.wait_done('key', 20)
        check('stopped helper: a Japanese key returns', japanese_ms < DEADLINE_MS,
              f'{japanese_ms} ms')
        check('stopped helper: the key reaches the program', japanese.text() == 'a',
              f'the program got "{japanese.text()}"')
        next_ms = japanese.run('key i')
        check('stopped helper: the next key does not wait', next_ms < PROMPT_MS, f'{next_ms} ms')
        korean.run('key k s space')
        check('stopped helper: Korean composes', korean.text() == '한 ',
              f'the program got "{korean.text()}"')
        japanese.close()
        korean.close()


def hotkeys():
    """Hotkeys switch between the last two languages."""
    engines = subprocess.run(['gsettings', 'list-recursively', 'org.nimfx.engines.nimfx-mozc'],
                             capture_output=True, check=False).returncode == 0
    if not engines:
        check('hotkeys: three languages are installed', False)
        return
    with daemon('hotkeys'):
        program = Program('hotkeys', 'focus', 'key Shift+space', 'key Shift+space')
        preedit = program.compose()
        check('hotkeys: the second press goes back to the first language',
              preedit == '한', f'the preedit is "{preedit}"')

        # The order is Korean, something else, English after these keys.
        program.run('key Hangul')
        program.run('key Shift+space')
        preedit = program.compose()
        check('hotkeys: they know the languages of other keys',
              preedit == '한', f'the preedit is "{preedit}"')

        # Control+Alt+space goes through all languages.
        reached = 0
        for _ in range(8):
            program.run('key Control+Alt+space')
            reached += program.compose() == '한'
        check('hotkeys: another key goes through all languages', 2 <= reached < 8,
              f'Korean came up {reached} times in 8 presses')
        program.close()


def tray_icon():
    return subprocess.run(['nimfx-tray-probe', 'icon'], check=False,
                          capture_output=True, text=True).stdout.strip()


def language_keys():
    """The tray shows which language each shortcut selects."""
    # A separate keyfile gives this daemon the defaults, including Rime.
    # Only the tray icon is needed, so skip the dictionaries.
    config = SESSION / 'language-keys'
    rime = config / 'nimfx' / 'rime'
    rime.mkdir(parents=True, exist_ok=True)
    (rime / 'default.custom.yaml').write_text('patch:\n  schema_list: []\n', encoding='utf-8')
    with daemon('language-keys', XDG_CONFIG_HOME=str(config)):
        program = Program('language-keys', 'focus', 'key Hangul')
        for key, expected in [
            ('Zenkaku_Hankaku', 'nimfx-mozc'),
            ('Hangul', 'nimfx-libhangul'),
            ('Shift+space', 'nimfx-mozc'),
            ('Shift+space', 'nimfx-libhangul'),
            ('Hangul', 'nimfx-system-keyboard'),
            ('Shift_L', 'nimfx-rime-simplified'),
            ('Shift_R', 'nimfx-system-keyboard'),
            ('Shift_R', 'nimfx-rime-simplified'),
            ('Shift_L', 'nimfx-system-keyboard'),
        ]:
            program.run(f'key {key}')
            shown = tray_icon()
            check(f'language keys: {key} selects {expected}', shown == expected, f'got "{shown}"')
        program.close()


def changed_settings():
    """A daemon that runs follows the settings."""
    hotkeys_option = ('org.nimfx', 'hotkeys')
    shortcut_option = ('org.nimfx.engines.nimfx-libhangul', 'shortcuts-to-lang')
    languages_option = ('org.nimfx', 'hidden-active-engines')

    def change(option, value):
        """Returns the old value."""
        old = subprocess.run(['gsettings', 'get', *option], check=True, capture_output=True,
                             text=True).stdout.strip()
        set_option(*option, value)
        time.sleep(0.3)
        return old

    with daemon('changed-settings'):
        program = Program('changed-settings', 'focus')
        old_hotkeys = change(hotkeys_option, "['<Control> k']")
        program.run('key Shift+space')
        check('changed settings: the old hotkey does nothing', program.compose() == '한')
        program.run('key Control+k')
        english = program.compose()
        program.run('key Control+k')
        korean = program.compose()
        check('changed settings: the new hotkey works', (english, korean) == ('', '한'),
              f'the preedits are "{english}" and "{korean}"')

        program.run('key Control+k')
        old_shortcut = change(shortcut_option, "['<Control> i']")
        program.run('key Control+i')
        check('changed settings: the new shortcut of a language works', program.compose() == '한')

        before = program.text()
        program.run('key g k s')
        old_languages = change(languages_option, "['nimfx-system-keyboard']")
        program.run('key a')
        check('changed settings: a language that is turned off keeps its syllable',
              program.text() == before + '한a', f'the program got "{program.text()}"')
        change(languages_option, old_languages)
        program.run('key Control+i')
        check('changed settings: the language works after it is turned on again',
              program.compose() == '한')

        change(shortcut_option, old_shortcut)
        change(hotkeys_option, old_hotkeys)
        program.close()


def tray_menu():
    """The menu of the tray item changes the language and the keyboard layout."""
    items = [
        # The label, the icon, the keys and what they compose
        ('System Keyboard', 'nimfx-system-keyboard', 'k g s', ''),
        ('Sebeolsik 390', 'nimfx-libhangul', 'k g s', '근'),
        ('Dubeolsik', 'nimfx-libhangul', 'g k s', '한'),
    ]
    with daemon('tray-menu'):
        program = Program('tray-menu', 'focus')
        for label, icon, keys, syllable in items:
            clicked = subprocess.run(['nimfx-tray-probe', 'click', label], check=False)
            time.sleep(0.3)
            preedit = program.compose(keys)
            check(f'tray menu: {label}', clicked.returncode == 0 and preedit == syllable,
                  f'the preedit is "{preedit}"')
            shown = tray_icon()
            check(f'tray menu: {label}: the icon follows', shown == icon, f'it is "{shown}"')
        program.close()


def protocol_versions():
    """The daemon and the programs may come from different packages, because
    running programs keep the old library after an upgrade."""
    header = struct.Struct('=IHHI')
    hello, hello_reply = 1, 0x100
    magic = 0x58464d4e

    def greet(lowest, highest):
        with socket.socket(socket.AF_UNIX) as connection:
            connection.settimeout(5)
            connection.connect(str(SOCKET))
            body = struct.pack('=HH', lowest, highest)
            connection.sendall(header.pack(len(body), hello, 0, magic) + body)
            try:
                length, kind, _, serial = header.unpack(
                    connection.recv(header.size, socket.MSG_WAITALL))
                body = connection.recv(length, socket.MSG_WAITALL)
            except (OSError, struct.error):
                return None
            return struct.unpack_from('=H', body)[0] \
                if (kind, serial) == (hello_reply, magic) else None

    def closes_connection(message):
        with socket.socket(socket.AF_UNIX) as connection:
            connection.settimeout(5)
            connection.connect(str(SOCKET))
            connection.sendall(message)
            try:
                return connection.recv(1) == b''
            except ConnectionResetError:
                return True
            except TimeoutError:
                return False

    with daemon('versions') as process:
        check('versions: a newer program and this daemon find a common version',
              (greet(1, 99) or 0) >= 1)
        check('versions: a program without a common version gets an answer',
              greet(98, 99) == 0)
        # The library of Nimf and early versions of Nimfx sent this first. The first
        # number is the context, and an old program can have many.
        check('versions: the daemon closes the connection of an old program',
              all(closes_connection(struct.pack('=HxxiHxx', context, 1, 0))
                  for context in (1, 10, 200, 60000)))
        check('versions: the daemon closes the connection of a foreign program',
              closes_connection(b'GET / HTTP/1.1\r\n\r\n'))
        program = Program('current', 'focus', 'key g k s space')
        check('versions: the daemon still serves the others',
              process.poll() is None and program.text() == '한 ')
        program.close()

    refusal = struct.pack('=H', 0)
    # The daemon from before the greeting closes the connection at once.
    for name, answer in (('a daemon without a common version',
                          header.pack(len(refusal), hello_reply, 0, magic) + refusal),
                         ('a daemon from before the greeting', b'')):
        meet_other_daemon(name, answer)


def meet_other_daemon(name: str, answer: bytes) -> None:
    """Runs a program with a daemon that sends only the given answer."""
    SOCKET.parent.mkdir(mode=0o700, exist_ok=True)
    SOCKET.unlink(missing_ok=True)
    stopped = threading.Event()

    def serve(server: socket.socket) -> tuple[int, int]:
        greetings = probes = 0
        while not stopped.is_set():
            try:
                connection, _ = server.accept()
            except TimeoutError:
                continue
            with connection:
                connection.settimeout(5)
                if connection.recv(4096):
                    greetings += 1
                    if answer:
                        connection.sendall(answer)
                else:
                    # After an early close, the client checks whether the daemon still listens.
                    probes += 1
        return greetings, probes

    with socket.socket(socket.AF_UNIX) as server, ThreadPoolExecutor(max_workers=1) as worker:
        server.bind(str(SOCKET))
        SOCKET.chmod(0o600)
        server.listen()
        server.settimeout(0.1)
        result = worker.submit(serve, server)
        try:
            program = Program(name.replace(' ', '-'), 'focus')
            milliseconds = program.run('key a i a', 8)
            check(f'versions: {name}: keys pass at once',
                  milliseconds is not None and milliseconds < PROMPT_MS, f'{milliseconds} ms')
            if milliseconds is None:
                program.process.kill()
                program.process.wait()
            else:
                program.run('unfocus')
                program.run('focus')
                time.sleep(0.5)
                check(f'versions: {name}: the program gets all its keys', program.text() == 'aia')
                message = program.errors.read_text(encoding='utf-8')
                check(f'versions: {name}: the program says once what is wrong',
                      message.count('log out') == 1, message)
            program.close()
        finally:
            stopped.set()
            greetings, probes = result.result()
        check(f'versions: {name}: the program sends one greeting',
              greetings == 1, f'{greetings} greetings')
        check(f'versions: {name}: the program checks for a listener only after an early close',
              probes == (0 if answer else 1), f'{probes} probes')
    SOCKET.unlink(missing_ok=True)


cases = [composition, slow_program, handlers, surrounding_text, stopped_daemon, stopped_helper,
         hotkeys, language_keys, changed_settings, tray_menu, protocol_versions]
wanted = sys.argv[3:]
unknown = set(wanted).difference(case.__name__ for case in cases)
if unknown:
    sys.exit(f'FAIL clients: unknown cases: {", ".join(sorted(unknown))}')
for case in cases:
    if not wanted or case.__name__ in wanted:
        select_language(KOREAN)
        case()
sys.exit(min(failures, 100))
