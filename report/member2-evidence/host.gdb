set pagination off
set confirm off
set debuginfod enabled off
break helper_sret if env->sepc == 0x800020
run
info source
set $guest = env
printf "HOST before: priv=%d sepc=%#lx mstatus=%#lx\n", $guest->priv, $guest->sepc, $guest->mstatus
bt 3
finish
printf "HOST after: priv=%d mstatus=%#lx\n", $guest->priv, $guest->mstatus
detach
