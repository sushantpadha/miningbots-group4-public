#!/usr/bin/bash
function _mb_compfunc(){
    server_config_set=false
    player_config_set=false
    tls_set=false
    hostname_customized=false
    port_customized=false
    player_key_customized=false
    observer_key_customized=false
    player_name_customized=false
    observer_name_customized=false
    help_spec=false
    for c in "${COMP_WORDS[@]:1}"; do
        if [ "x${c:0:1}" == "x-" ]; then
            if [ "x${c:0:2}" == "x--" ]; then
                case ${c:2} in
                    server-config)
                        server_config_set=true
                        ;;
                    player-config)
                        player_config_set=true
                        ;;
                    enable-tls|disable-tls)
                        tls_set=true
                        ;;
                    server-hostname)
                        hostname_customized=true
                        ;;
                    server-port)
                        port_customized=true
                        ;;
                    player-key)
                        player_key_customized=true
                        ;;
                    observer-key)
                        observer_key_customized=true
                        ;;
                    player-name)
                        player_name_customized=true
                        ;;
                    observer-name)
                        observer_name_customized=true
                        ;;
                    help|usage)
                        help_spec=true
                esac
            else
                #handle short options
                case ${c:1} in
                    s)
                        hostname_customized=true
                        ;;
                    p)
                        port_customized=true
                        ;;
                    cs)
                        server_config_set=true
                        ;;
                    kp)
                        player_key_customized=true
                        ;;
                    ko)
                        observer_key_customized=true
                        ;;
                    np)
                        player_name_customized=true
                        ;;
                    no)
                        observer_name_customized=true
                        ;;
                    cp)
                        player_config_set=true
                        ;;
                    h|hu)
                        help_spec=true
                esac
            fi
        fi
    done
    case ${COMP_WORDS[$(($COMP_CWORD-1))]:1} in
        cs|cp)
            COMPREPLY=($(compgen -f ${COMP_WORDS[$COMP_CWORD]}))
            return
            ;;
    esac
    WORDS=""
    if $help_spec; then
        return
    else
        WORDS="$WORDS --help --usage -h -u"
    fi
    if ! $tls_set; then
        WORDS="$WORDS --enable-tls --disable-tls"
    fi
    if ! $hostname_customized; then
        WORDS="$WORDS --server-hostname= -s"
    fi
    if ! $port_customized; then
        WORDS="$WORDS --server-port= -p"
    fi
    if ! $server_config_set; then
        WORDS="$WORDS --server-config= -cs"
    fi
    if ! $player_key_customized; then
        WORDS="$WORDS --player-key= -kp"
    fi
    if ! $observer_key_customized; then
        WORDS="$WORDS --observer-key= -ko"
    fi
    if ! $player_name_customized; then
        WORDS="$WORDS --player-name= -np"
    fi
    if ! $observer_name_customized; then
        WORDS="$WORDS --observer-name= -no"
    fi
    if ! $player_config_set; then
        WORDS="$WORDS --player-config= -cp"
    fi
    COMPREPLY=($(compgen -W "$WORDS" "\\${COMP_WORDS[$COMP_CWORD]}" | tr -d ' '))
}

complete -F _mb_compfunc ./startup.sh
compopt -o nospace ./startup.sh
complete -F _mb_compfunc ./mb-client
compopt -o nospace ./mb-client
