#!/usr/bin/env python3
"""Stands in for mozc_emacs_helper in test-nimfx-mozc.

It keeps a separate composition for each session. FAKE_MODE selects a delay or
failure. FAKE_LOG names the file that records the commands."""
import os
import subprocess
import sys
import time

PAGE_SIZE, N_CANDIDATES = 9, 20
mode, _, delay = os.environ.get('FAKE_MODE', '').partition('=')
texts = {}
selected = {}


def answer(event, session, output=''):
    print(f'((emacs-event-id . {event})(emacs-session-id . {session})(output . ({output})))',
          flush=True)


def fail(event):
    """Returns whether the key still gets a normal answer."""
    if mode == 'exit':
        sys.exit(1)
    if mode == 'orphan':
        # mozc_server also keeps the pipe open.
        subprocess.Popen(['sleep', '3'])
        sys.exit(1)
    if mode == 'hang':
        time.sleep(60)
    if mode == 'slow':
        time.sleep(1)
    if mode == 'garbage':
        print('not an s-expression(', flush=True)
        return False
    if mode == 'error':
        print('((error . session-error)(message . "Session failed"))', flush=True)
        return False
    if mode == 'wrong-event':
        answer(event + 900, 1)
        return False
    if mode == 'no-candidates':
        answer(event, 1, '(consumed . t)(candidates . ((focused-index . 0)(size . 0)'
                         '(page-size . 9)(candidate ((index . 0)(value . "x")))))')
        return False
    return True


def type_key(session, key):
    """Returns the output for a key."""
    if key in ('wait', 'f1'):
        # Longer than any key may take, in a helper that worked before.
        time.sleep(60)
    text = texts.setdefault(session, '')
    index = selected.get(session)
    result = None
    if key.isdigit() and index is None:
        text += chr(int(key))
    elif not text:
        return '(consumed . nil)'
    elif key == 'enter':
        result, text, index = text if index is None else f'{text}{index}', '', None
    elif key == 'down' and index is not None:
        index = min(N_CANDIDATES - 1, index + 1)
    elif key == 'up' and index is not None:
        index = max(0, index - 1)
    elif key.isdigit():
        ch = chr(int(key))
        if mode == 'asdf-shortcuts' and ch in 'asdfghjkl':
            index = index // PAGE_SIZE * PAGE_SIZE + 'asdfghjkl'.index(ch)
            result, text, index = f'{text}{index}', '', None
        elif mode in ('asdf-shortcuts', 'no-shortcuts'):
            result, text, index = f'{text}{index}{ch}', '', None
        else:
            index = index // PAGE_SIZE * PAGE_SIZE + int(key) - ord('1')
            result, text, index = f'{text}{index}', '', None
    elif key == 'space':
        index = 0 if index is None else index + 1
    elif key in ('pagedown', 'pageup') and index is not None:
        index = (index // PAGE_SIZE + (1 if key == 'pagedown' else -1)) * PAGE_SIZE
    texts[session], selected[session] = text, index

    output = '(consumed . t)'
    if result is not None:
        output += f'(result . ((type . string)(value . "{result}")))'
    if text:
        output += (f'(preedit . ((cursor . {len(text)})(segment ((annotation . underline)'
                   f'(value . "{text}")))))')
    if index is not None:
        first = index // PAGE_SIZE * PAGE_SIZE
        items = []
        for i in range(first, min(first + PAGE_SIZE, N_CANDIDATES)):
            slot = i - first
            if mode == 'no-shortcuts':
                ann = f'(description . "d{i}")'
            elif mode == 'asdf-shortcuts':
                ann = f'(description . "d{i}")(shortcut . "{"asdfghjkl"[slot]}")'
            else:
                ann = f'(description . "d{i}")(shortcut . "{slot + 1}")'
            items.append(f'((index . {i})(value . "{text}{i}")(annotation . ({ann})))')
        items_str = ''.join(items)
        output += (f'(candidate-window . ((focused-index . {index})(size . {N_CANDIDATES})'
                   f'(page-size . {PAGE_SIZE})(candidate {items_str})))')
    return output


print('((mozc-emacs-helper . t)(version . "0")(config . ((preedit-method . roman))))', flush=True)
failed = False
last_session = 0
for line in sys.stdin:
    event, command, *arguments = line.strip('()\n').split()
    if 'FAKE_LOG' in os.environ:
        with open(os.environ['FAKE_LOG'], 'a', encoding='utf-8') as log:
            print(command, *arguments, file=log)
    if command == 'CreateSession':
        last_session += 1
        if mode == 'slow-session' and last_session == 2:
            time.sleep(float(delay))
        answer(event, last_session)
    elif command == 'DeleteSession':
        answer(event, arguments[0])
    elif failed or fail(int(event)):
        failed = True
        if mode == 'slow-session' and arguments[0] == '2':
            time.sleep(float(delay))
        answer(event, arguments[0], type_key(arguments[0], arguments[-1]))
        if mode == 'exit-later':
            sys.exit(0)
