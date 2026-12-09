# Exemplos

Cenários prontos para quem acabou de baixar o projeto rodar sem precisar escolher `N` e `X`.

## Primeiros passos

```sh
make check-env                     # confere se a máquina tem tudo o que é preciso
make example                       # compila (se preciso) e roda o cenário 01_small
make example SCENARIO=05_large     # roda outro cenário
make examples                      # roda todos os cenários, sem interação
```

Ou, diretamente pelo script:

```sh
examples/run_example.sh                    # lista os cenários
examples/run_example.sh 03_tight_patience  # roda um cenário
examples/run_example.sh 06_infinite        # modo infinito: pressione 's' para parar
examples/run_example.sh --auto 06_infinite # envia 's' sozinho após STOP_AFTER segundos
examples/run_example.sh --auto all         # todos os cenários
```

O script compila o projeto automaticamente se os binários não existirem. Cada execução
roda num diretório temporário em `/tmp`, então os arquivos `demanda.txt`, `lng.txt` e
`analyst.pid` não sujam o repositório.

## Cenários

| Cenário | N | X (ms) | O que demonstra |
|---|---|---|---|
| `01_small` | 10 | 100 | Execução rápida; um único lote do Analista |
| `02_generous_patience` | 50 | 10000 | Paciência enorme: taxa esperada de 100% |
| `03_tight_patience` | 200 | 2 | Paciência curta: parte dos clientes pode ficar insatisfeita |
| `04_zero_patience` | 20 | 0 | Ninguém pode ficar satisfeito: taxa 0% |
| `05_large` | 1000 | 50 | Carga maior: 100 lotes do Analista |
| `06_infinite` | 0 | 100 | Modo infinito, encerrado com a tecla `s` |

Os resultados (taxa e tempo) variam entre execuções e entre máquinas. O `04_zero_patience`
sempre dá 0%, porque qualquer atendimento leva mais de 0 ms. O `02_generous_patience` só
deixa de dar 100% se algum cliente esperar mais de 5 s (paciência da prioridade alta).

## Criar um cenário novo

Crie `examples/scenarios/<nome>.conf`:

```sh
# Comentário livre
DESCRIPTION="descrição curta"
N=100
X=20
STOP_AFTER=5   # opcional; só usado com --auto quando N=0 (padrão: 3)
```

O arquivo é lido como pares `CHAVE=valor`, sem ser executado como script.

## Saídas de exemplo

- [`sample_output_01_small.txt`](sample_output_01_small.txt)
- [`sample_output_05_large.txt`](sample_output_05_large.txt)

São saídas reais capturadas numa execução em Ubuntu 24.04 no WSL2. Os PIDs e os tempos
serão diferentes na sua máquina.
