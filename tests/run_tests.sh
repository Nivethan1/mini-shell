#!/usr/bin/env bash
# Feeds commands to mini-shell on stdin and compares what comes out.
# Usage: ./tests/run_tests.sh   (or: make test)

SHELL_BIN="$(cd "$(dirname "$0")/.." && pwd)/mini-shell"
pass=0
fail=0

if [ ! -x "$SHELL_BIN" ]; then
    echo "build first: make"
    exit 1
fi

# Each test runs in its own empty temp directory so file tests don't collide.
# check NAME EXPECTED_OUTPUT INPUT [EXPECTED_EXIT]
check() {
    local name="$1" expected="$2" input="$3" want_exit="${4:-0}"
    local dir actual code
    dir=$(mktemp -d)
    actual=$(cd "$dir" && printf '%s\n' "$input" | timeout 5 "$SHELL_BIN" 2>&1)
    code=$?
    # job PIDs change every run, so "[1234]" becomes "[PID]"
    actual=$(printf '%s' "$actual" | sed -E 's/^\[[0-9]+\]/[PID]/')
    rm -rf "$dir"

    if [ "$actual" == "$expected" ] && [ "$code" -eq "$want_exit" ]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL: $name"
        echo "  expected (exit $want_exit): $(printf '%q' "$expected")"
        echo "  actual   (exit $code): $(printf '%q' "$actual")"
    fi
}

# basic commands
check "simple command"        "hello world"   "echo hello world"
check "extra spaces ignored"  "a b"           "   echo    a     b   "
check "empty lines skipped"   "x"             $'\n\n   \necho x'
check "double quotes"         "a   b"         'echo "a   b"'
check "single quotes"         'it is "fine"'  "echo 'it is \"fine\"'"
check "quotes inside a word"  "ab  c"         'echo a"b  c"'
check "quoted special chars"  "a | b > c"     'echo "a | b > c"'
check "command not found"     "mini-shell: nosuchcmd: command not found" "nosuchcmd"

# built-ins
# cd is logical by default, like other shells: on macOS /tmp is a symlink to /private/tmp, yet
# "cd /tmp; pwd" prints /tmp and "cd .." goes back to /. pwd -P shows the physical path.
TMP_PHYSICAL=$(cd /tmp && /bin/pwd -P)
check "cd and pwd"            "/tmp"          $'cd /tmp\npwd'
check "pwd -P resolves links" "$TMP_PHYSICAL" $'cd /tmp\npwd -P'
check "cd .. is logical"      "/"             $'cd /tmp\ncd ..\npwd'
check "cd relative path"      "/tmp"          $'cd /\ncd tmp\npwd'
check "cd updates PWD"        "/tmp"          $'cd /tmp\nprintenv PWD'
check "cd sets OLDPWD"        "/tmp"          $'cd /tmp\ncd /\nprintenv OLDPWD'
check "cd - goes back"        $'/tmp\n/tmp'   $'cd /tmp\ncd /\ncd -\npwd'
check "pwd bad option"        "pwd: -x: invalid option" "pwd -x" 0
check "cd bad dir"            "cd: /nope: No such file or directory" "cd /nope"
check "cd bad dir keeps PWD"  $'cd: /nope: No such file or directory\n/tmp' $'cd /tmp\ncd /nope\npwd'
check "cd with no args goes home" "$HOME"     $'cd\npwd'
# A redirected pwd runs /bin/pwd, which must still see the shell's directory.
PWD_OUT="/tmp/mini-shell-pwd-test-$$"
check "redirected pwd"        "/"             $'cd /\npwd > '"$PWD_OUT"$'\ncat '"$PWD_OUT"
rm -f "$PWD_OUT"
check "exit with code"        ""              "exit 7" 7
check "exit stops the shell"  ""              $'exit\necho never'
check "exit uses last status" ""              $'false\nexit' 1
check "EOF exits cleanly"     "done"          "echo done"

# redirection
check "output redirect"       "hi"            $'echo hi > f\ncat f'
check "redirect truncates"    "second"        $'echo first > f\necho second > f\ncat f'
check "append redirect"       $'one\ntwo'     $'echo one > f\necho two >> f\ncat f'
check "input redirect"        "3"             $'printf "a\\nb\\nc\\n" > f\nwc -l < f'
check "in and out together"   "C"             $'echo c > in\ntr a-z A-Z < in > out\ncat out'
check "missing input file"    "mini-shell: nofile: No such file or directory" "cat < nofile"

# pipes
check "two-stage pipe"        "3"             'printf "a\nb\nc\n" | wc -l'
check "three-stage pipe"      $'A\nB'         'printf "c\nb\na\n" | sort | head -n 2 | tr a-z A-Z'
check "pipe with redirects"   "2"             $'printf "x\\ny\\n" > f\ncat < f | wc -l > n\ncat n'
check "pipe closes properly"  $'y\ny'         "yes | head -n 2"
check "pipeline status is last cmd" ""        $'true | false\nexit' 1

# background jobs
check "background job reported" $'[PID]\nfg first\n[PID] done (exit 0)' $'sleep 0.3 &\necho fg first\nsleep 0.5\ntrue'
check "background output"     $'[PID]\n[PID] done (exit 0)\nbg' $'echo bg > f &\nsleep 0.3\ncat f'

# syntax errors (the shell reports them and keeps going)
check "leading pipe"          $'mini-shell: syntax error near \'|\'\nok' $'| ls\necho ok'
check "redirect with no command" $'mini-shell: missing command\nok'     $'> f\necho ok'
check "trailing pipe"         $'mini-shell: syntax error near \'|\'\nok' $'ls |\necho ok'
check "double pipe"           $'mini-shell: syntax error near \'|\'\nok' $'ls | | wc\necho ok'
check "redirect without file" $'mini-shell: expected a file name after \'>\'\nok' $'echo hi >\necho ok'
check "unterminated quote"    $'mini-shell: unterminated " quote\nok'  $'echo "oops\necho ok'
check "& in the middle"       $'mini-shell: \'&\' is only allowed at the end of a line\nok' $'ls & ls\necho ok'

echo
echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
