#!/bin/sh
# WindClone shell usability check (0.1.914): aliases, export to children,
# set/unset, shell functions and ~user from /etc/passwd.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixsh3: $name ok"
        ok=$((ok + 1))
    else
        echo "unixsh3: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}

# Alias changes the command that really runs, list and unalias work.
alias ls='echo ALIAS-LS'
check alias_runs "$(ls /missing_path)" "ALIAS-LS /missing_path"
check alias_list "$(alias ls)" "ls='echo ALIAS-LS'"
unalias ls
alias

# export is visible to a child process; set lists it; unset removes it.
export WC_CHILD=visible
check export_child "$(sh -c 'echo $WC_CHILD')" visible
set > /tmp/unixsh3_set
check set_lists "$(grep -c '^WC_CHILD=visible$' /tmp/unixsh3_set)" 1
unset WC_CHILD
check unset_hides "$(sh -c 'echo x$WC_CHILD')" x

# Shell function with arguments.
greet() {
    echo "FUNC-$1-$2"
}
check function_runs "$(greet ok two)" "FUNC-ok-two"

# ~user comes from /etc/passwd: cd lands in the home, ls and redirection use it.
if ! getent passwd user > /dev/null 2>&1; then
    useradd -m user > /tmp/unixsh3_useradd 2>&1
fi
mkdir -p /home/user
printf 'HOME-USER\n' > /home/user/marker.txt
cd ~user
check tilde_cd_pwd "$(pwd)" /home/user
read m < marker.txt
check tilde_cd_marker "$m" HOME-USER
check tilde_ls "$(ls -d ~user)" /home/user
echo redir > ~user/out.txt
read r < ~user/out.txt
check tilde_redir "$r" redir

if [ "$bad" = 0 ]; then
    echo "unixsh3: ALL OK ($ok checks)"
else
    echo "unixsh3: $bad FAILURES"
    exit 1
fi
