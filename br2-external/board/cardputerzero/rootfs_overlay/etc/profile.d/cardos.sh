# Rootfs en lecture seule : historique et fichiers perso dans /data/home
export HISTFILE=/data/home/.history
# Programmes perso : /data/home/bin ; paquets pip : /data/home/.local
export PYTHONUSERBASE=/data/home/.local
export PIP_USER=1
export PIP_ROOT_USER_ACTION=ignore
export PATH="/data/home/bin:/data/home/.local/bin:$PATH"
export EDITOR=nano
export PAGER=less
alias ll='ls -la'
if [ -n "$BASH_VERSION" ]; then
	PS1='\[\e[32m\]\u@cardos\[\e[0m\]:\[\e[34m\]\w\[\e[0m\]\$ '
	[ -r /usr/share/bash-completion/bash_completion ] && . /usr/share/bash-completion/bash_completion
fi
