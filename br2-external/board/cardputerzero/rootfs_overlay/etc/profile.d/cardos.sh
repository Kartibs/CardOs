# Rootfs en lecture seule : historique et fichiers perso dans /data/home
export HISTFILE=/data/home/.history
export EDITOR=nano
export PAGER=less
alias ll='ls -la'
if [ -n "$BASH_VERSION" ]; then
	PS1='\[\e[32m\]\u@cardos\[\e[0m\]:\[\e[34m\]\w\[\e[0m\]\$ '
	[ -r /usr/share/bash-completion/bash_completion ] && . /usr/share/bash-completion/bash_completion
fi
