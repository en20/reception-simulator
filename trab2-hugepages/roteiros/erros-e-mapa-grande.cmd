# erros de sintaxe/estado e mapa com mais de 128 bytes
alloc 4 first
show
init 0
init 200
alloc 0 first
alloc 10 foo
alloc 10
freeid 99
freeaddr 3
defrag xyz
bogus 1 2
stats extra
alloc 30 first
alloc 30 best
alloc 30 worst
alloc 30 next
alloc 30 next
alloc 30 next
alloc 30 next
freeid 2
freeid 4
alloc 25 best
alloc 25 worst
alloc 25 next
freeaddr 0
show
defrag init
show
defrag end
defrag opt
stats
