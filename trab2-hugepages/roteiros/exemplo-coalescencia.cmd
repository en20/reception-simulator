# Liberações que provocam coalescência e alocação que falha
init 48
alloc 8 first
alloc 8 first
alloc 8 first
alloc 8 first
alloc 8 first
freeid 2
freeid 4
# buracos de 8 em @8, @24 e @40: 24 bytes livres, mas nenhum com 20 contíguos
alloc 20 first
# liberar o id=3 une @8 +8B, @16 +8B e @24 +8B num buraco de 24
freeid 3
alloc 20 first
freeaddr 0
defrag opt
