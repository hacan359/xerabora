# RetroAchievements PS1 pela rede

## Problema

RetroAchievements por POPStarter/POPS pode falhar enquanto o mesmo jogo
funciona por outro método de armazenamento. O caso específico tratado aqui
é a telemetria pela rede: o IOP deve iniciar DEV9/SMAP, ler memória PS1
via SIF e enviar snapshots ao cliente.

O suporte não depende de Ember.

## Caminho atual

1. O OPL identifica o `.VCD` em `POPS/`.
2. O OPL calcula o hash PS1 e a serial.
3. O OPL grava `POPS/MODULE_9.IRX`.
4. `rapops` inicializa a rede.
5. `rapull` lê a RAM PS1 do EE.
6. `raudp` envia snapshots `RA15`.
7. O cliente reassembla o snapshot e executa o rcheevos.

Arquivos principais:

- `opl/src/bdmsupport.c`
- `opl/modules/network/rapops/rapops.c`
- `opl/modules/network/rapull/rapull.c`
- `opl/modules/network/raudp/raudp.c`
- `opl/modules/network/common/rapops_cfg.h`
- `protocol/PROTOCOL.md`

## Correção aplicada

### Inicialização defensiva da rede

POPS pode já carregar DEV9, SMSUTILS ou SMSTCPIP. Uma falha ao carregar
novamente um desses módulos não deve cancelar toda a integração; o módulo
existente pode continuar válido.

SMAP ainda é obrigatório, pois `raudp` depende da transmissão/exportação
SMAP.

### Alinhamento das leituras PS1

`sceSifGetOtherData` transfere dados entre EE e IOP. O buffer de staging
agora recebe padding/alinhamento de 16 bytes, conforme o requisito de
leitura descrito pelo código do projeto.

### Contador separado de falhas RPC

O campo `dma_fail` do snapshot passa a representar falhas de RPC/transferência
ao invés de permanecer sempre zero. O campo `ds` continua acumulando
leituras que o console marcou como falhas.

## Diagnóstico

Procure no relatório do xeRAbora e na página FAST:

- `frames`: snapshots válidos recebidos;
- `ds/ee_skipped`: leituras PS1 que falharam;
- `bad/console_torn`: snapshots tornados;
- `fail`: falhas de envio UDP;
- `rxq`: backlog de recebimento;
- `n/vb`: entradas e bytes da watch list.

Interpretação inicial:

| Estado | Causa provável |
|---|---|
| Frames 0, magic inválido | `rapops` não iniciou ou `rapull` não criou a lista |
| Frames 1 e parado | primeira leitura RPC bloqueada ou EE não respondeu |
| `ds` cresce | `sceSifGetOtherData` retorna erro |
| `bad` cresce | cache, DMA ou geração tornada |
| `fail` cresce | rede/SMAP/UDP |
| `n=0` ou `vb=0` | watch list não chegou ao módulo |

## Validação

Antes de declarar a correção concluída, valide em hardware:

1. `POPS/MODULE_9.IRX` existe após a preparação.
2. A rede do PS2 tem IP válido.
3. O xeRAbora recebe o handshake.
4. O primeiro snapshot é válido.
5. `seq` cresce.
6. `ds` fica estável.
7. O valor monitorado muda no jogo.
8. Um achievement conhecido desbloqueia.
9. Um leaderboard conhecido atualiza.
10. POPS continua funcionando após sair do jogo.

Não há como validar somente no código se o endereço e o servidor SIF
existem no modelo específico de POPS/POPStarter.
