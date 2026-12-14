# FUOTA no firmware (enddevice-2) — Plano de implementação

> **Para quem executa:** cada tarefa tem um brief próprio em `.superpowers/fuota-fw/exec/tN-brief.md`
> (fora do git), com o código pronto. O subagente local (`qwen4-local` / `qwen4-35b-a3b`) executa
> uma tarefa por vez; o controlador revisa (testes de host, build, mutação) antes de liberar a
> próxima. Os passos usam `- [ ]` para acompanhamento.

**Objetivo:** a placa recebe firmware por LoRaWAN (ChirpStack 4.17, multicast Classe C), aplica o
patch no slot inativo e relata no fPort 4 qual firmware está rodando.

**Arquitetura:** módulos de lógica pura em C (contrato, chaves e MIC, comandos TS005/TS004,
decodificador de redundância), testados no host contra os vetores do ChirpStack. Em volta deles,
três peças de placa: Classe C/multicast no `lorawan_handler`, bloco recebido gravado na flash por
endereço, e a aplicação do patch com `esp_delta_ota` + confirmação ou rollback.

**Stack:** ESP-IDF v5.5.3, RadioLib 7.6.0, `espressif/esp_delta_ota` 1.1.4, mbedTLS (AES), NVS.

**Spec:** `isi-iot-platform/docs/superpowers/specs/2026-12-11-fuota-lorawan-design.md`
(seções 6, 8, 9 e anexo A). Substitui, para o firmware, o plano
`docs/superpowers/plans/2026-04-24-fuota-lorawan.md` (fase 0 já está em `main_dev`; TS006 saiu).

## Restrições globais

- Branch `feat/fuota-firmware`, criada de `origin/main_dev` (`e6b77b2`) e rebaseada em `93bb60b`
  depois do merge do PR 35. PRs para `main_dev`.
  **Agente nunca abre nem mergeia `main_dev → main`:** merge em `main` é release no campo.
- "Nenhum caminho deixa a placa sem firmware válido."
- "Nada de chave em log, banco ou saída de comando." A AppKey nunca aparece em `ESP_LOG*`.
- TS005 **v2** no fPort 200, TS004 **v2** no fPort 201, relatório no fPort **4** (12 bytes).
  Sem TS006.
- O relatório existe nas 4 variantes. O FUOTA só nas de 4 MB (`CONFIG_FUOTA_ENABLED`).
- O bloco recebido fica em `0x3B0000`–`0x400000`, acessado **por endereço**: a região não tem
  entrada na tabela de partições das placas em campo e a tabela não muda por OTA.
- Pacote inteiro ≤ 262.144 B. Slot OTA = 1.703.936 B.
- MIC como o ChirpStack 4.17 calcula: `FragIndex = 0` e `Descriptor = 00 00 00 00` no B0.
- Firmware novo convive com o `www` antigo (FUOTA não troca a partição `www`).
- `test/host/vetores_contrato.json` é cópia idêntica do arquivo da plataforma
  (SHA-256 `52d109c406432f7eeb48adb16c87ee6521035e90839dc4d41dc29faf43f1fabf`).
- Gates de toda tarefa: `make -C test/host` (sai 0) **e** `idf.py build` (sai 0, sem warning novo
  nos arquivos tocados). `sdkconfig` é rastreado e o build o altera: `git checkout -- sdkconfig`
  antes de cada commit.

## Fatos conferidos em 14/12/2026

| Fato | Onde |
|---|---|
| `origin/main_dev` builda limpo (`idf.py build`, sai 0) | build de base nesta worktree |
| RadioLib 7.5.0 recusa todo DR válido no `startMulticastSession` (condição invertida) | `LoRaWAN.cpp:1133` da 7.5.0 |
| RadioLib 7.6.0 corrige isso e abre/fecha a janela RxC no início/fim da sessão multicast | notas da 7.6.0; `LoRaWAN.cpp:1169` |
| 7.6.0: `startMulticastSession(cls, mcAddr, mcAppSKey, mcNwkSKey, fCntMin, fCntMax, mcFreq em Hz, mcDr)` | `LoRaWAN.h:673` |
| Pacote de aplicação: o callback recebe `(dados, tamanho)`; o uplink no fPort do pacote é aceito se o pacote está habilitado | `LoRaWAN.cpp:1219-1221, 2205` |
| Quadro multicast no fPort 201 também chega pelo callback do TS004 (via `getDownlinkClassC`) | `LoRaWAN.cpp:2205` |
| `lorawan_send` aceita até 51 B e chama o callback **dentro** do mutex: callback só copia para fila | `lorawan_handler.cpp` |
| `health_monitor` só confirma a imagem nova com Wi-Fi conectado: placa sem Wi-Fi nunca confirma | `health_monitor.c:95-110` |
| `mbedtls` CMAC não está ligado no `sdkconfig.defaults` | `grep CMAC sdkconfig.defaults*` |
| `CONFIG_FUOTA_ENABLED` depende de `WIFI_ENABLED`; `clock_sync` (TS003) só compila com `WIFI_ENABLED` | `Kconfig.projbuild`, `main/CMakeLists.txt` |
| fPorts 3 e 11 (alarmes) estão em `main_dev` desde o merge do PR 35 (`93bb60b`, 14/12/2026). A bancada dele está pendente | `gh pr view 35` |
| Com `"7.6.0"` no manifesto, o `idf.py build` passa sem mudar nenhum fonte, mas o gerenciador refaz o lock inteiro e sobe junto `led_strip` 3.0.3 → 3.1.1 e `littlefs` 1.20.3 → 1.23.4. Binário `4mb_standard` desse build: 1.295.520 B (base: 1.293.632 B) | build de teste nesta worktree, desfeito |
| Nenhuma placa enddevice-2 ligada por USB nesta máquina (`/dev/ttyACM0` é um celular) | `ls /dev/ttyUSB*`, `udevadm info` |

## Decisões (itens da seção 13 da spec)

1. **RadioLib 7.6.0 fixa** (`"7.6.0"`, não `^`): menor passo que tem as duas correções de
   multicast. Vai para as 4 variantes, então tem tarefa e revisão próprias.
2. **Região de flash:** `esp_flash_read/write/erase_region(NULL, …)` com base `0x3B0000` e tamanho
   `0x50000`. Na inicialização o módulo confere que a flash tem 4 MB e que nenhuma partição da
   tabela cruza a região; se cruzar, o FUOTA fica desligado e o `FragSessionSetupAns` responde
   `NotEnoughMemory`.
3. **Decodificador de redundância:** fragmento que chega vai direto para a flash em
   `(N−1) × FragSize`. Em RAM ficam o mapa de fragmentos recebidos (bitset) e as linhas de
   paridade dos perdidos, com teto de **128 fragmentos perdidos** (≈ 30,6 KB + matriz de 2 KB,
   alocados no setup; sem memória, responde `NotEnoughMemory`). Linha de paridade não vai para a
   flash porque ela é regravada a cada combinação, e NOR não regrava sem apagar.
4. **Persistência (NVS):** namespace `fwrep`, chave `last_res` (último resultado, todas as
   variantes); namespace `fuota`, chaves `sess_cnt` (último `SessionCnt` aceito) e `pending`
   (tentativa em andamento: estágio + `digest8` alvo).
5. **AES/CMAC:** CMAC (RFC 4493) escrito em C puro sobre uma função de bloco
   `fuota_aes128_encrypt_block()`. Na placa ela chama o mbedTLS; no host, um AES de teste. Não
   liga `CONFIG_MBEDTLS_CMAC_C` e deixa chaves e MIC testáveis no host.
6. **Confirmação da imagem:** no boot em `PENDING_VERIFY` com `fuota/pending` gravado, quem decide
   é o FUOTA (join em até 10 min → confirma; senão rollback). O `health_monitor` não confirma nem
   invalida nesse caso. Imagem que chegou por Wi-Fi segue a regra atual.
7. **Sem retomada após queda de energia no meio da sessão:** a placa reinicia, encontra
   `fuota/pending` em estágio "recebendo" e relata motivo 4, resultado 7.
8. **Relógio:** o início da sessão Classe C usa o TS003 que já existe. Sem relógio sincronizado, a
   placa abre a sessão na hora em que recebe o `McClassCSessionReq` e responde `TimeToStart = 0`.

## Estrutura de arquivos

| Arquivo | Responsabilidade | Variantes |
|---|---|---|
| `main/fw_report/fw_contract.{h,c}` | Cabeçalho `LFU1`, relatório de 12 B, variante pelas opções de build, fPorts reservados (C puro) | todas |
| `main/fw_report/fw_sched.{h,c}` | Quando enviar o relatório: motivo 1, 24 h, 3 quadros do resultado, repetição após falha (C puro) | todas |
| `main/fw_report/fw_report.{h,c}` | Digest em execução, último resultado (NVS), task de envio | todas |
| `main/fuota/fuota_crypto.{h,c}` | Derivação das chaves e MIC (C puro) | 4 MB |
| `main/fuota/fuota_aes_mbedtls.c` | `fuota_aes128_encrypt_block()` da placa | 4 MB |
| `main/fuota/fuota_ts005.{h,c}` | Leitura/montagem dos comandos TS005 (C puro) | 4 MB |
| `main/fuota/fuota_frag.{h,c}` | `FragSessionSetup` e decodificador de redundância (C puro) | 4 MB |
| `main/fuota/fuota_store.{h,c}` | Região de flash por endereço + estado em NVS | 4 MB |
| `main/fuota/fuota_apply.{h,c}` | MIC, cabeçalho, digest base, `esp_delta_ota`, validação, reinício | 4 MB |
| `main/fuota/fuota_manager.{h,c}` | Máquina de estados: filas dos callbacks, respostas, sessão, confirmação | 4 MB |
| `main/lorawan/lorawan_handler.{h,cpp}` | + multicast Classe C, + `lorawan_poll_class_c()` | todas |
| `main/health/health_monitor.c` | Cede a confirmação da imagem ao FUOTA | todas |
| `main/main.c` | Task do relatório; leitura a cada 5 min durante a sessão | todas |
| `main/config/config_manager.c`, `api_lorawan.c` | Porta de leitura recusa 3, 4, 10, 11, 200, 201, 202 | todas |
| `test/host/*` | `Makefile`, vetores, `aes128_host.c`, um `test_*.c` por módulo puro | — |
| `docs/FUOTA.md` | Reescrito (hoje cita o `chirpstack-fuota-server`) | — |

## Interfaces fixas

T1 (`fw_contract.h`):

```c
#define FW_REPORT_FPORT 4
#define FW_REPORT_LEN   12
#define FW_DIGEST_LEN   32
#define LFU1_HEADER_LEN 76
#define LFU1_MAX_PACKAGE 262144u
typedef enum { FW_REASON_BOOT = 1, FW_REASON_PERIODIC, FW_REASON_FUOTA_APPLIED, FW_REASON_FUOTA_FAILED } fw_report_reason_t;
typedef enum { FW_RESULT_NONE = 0, FW_RESULT_OK, FW_RESULT_WRONG_BASE, FW_RESULT_BAD_MIC,
               FW_RESULT_PATCH_FAILED, FW_RESULT_BAD_IMAGE, FW_RESULT_ROLLBACK, FW_RESULT_INCOMPLETE } fw_result_t;
typedef enum { FW_VARIANT_4MB_STANDARD = 1, FW_VARIANT_4MB_THERMOCOUPLE, FW_VARIANT_2MB_STANDARD, FW_VARIANT_2MB_HEADLESS } fw_variant_t;
typedef struct { uint32_t target_size; uint8_t base_digest[32]; uint8_t target_digest[32]; } lfu1_header_t;
bool fw_report_encode(uint8_t reason, uint8_t result, uint8_t variant, const uint8_t digest[32], uint8_t out[12]);
lfu1_status_t lfu1_parse_header(const uint8_t head[76], size_t package_len, uint32_t slot_size, lfu1_header_t *out);
```

T3 (`fw_report.h`):

```c
esp_err_t fw_report_init(void);                 /* variante + last_res do NVS */
void fw_report_task(void *param);               /* lê o digest; motivo 1 após o join; motivo 2 a cada 24 h */
void fw_report_notify(fw_report_reason_t reason, fw_result_t result);  /* grava o resultado; 3 envios, 1 min entre eles */
const uint8_t *fw_report_running_digest(void);  /* 32 bytes; NULL até a task ler o digest */
uint8_t fw_report_variant(void);                /* 0 = build que não é um dos 4 SKUs: não relata */
```

O digest é lido na task (pilha própria de 4096), não no `app_main`: `esp_partition_get_sha256`
confere a imagem inteira. Quem usa `fw_report_running_digest()` trata `NULL` como "ainda não sei"
(T8 responde `WrongDescriptor`).

T3 (`fw_contract.h` e `fw_sched.h`, C puro):

```c
uint8_t fw_variant_select(unsigned flash_mb, bool thermocouple, bool wifi, bool oled);  /* 0 = não é SKU */
bool fw_port_is_reserved(uint8_t port);         /* 3, 4, 10, 11, 200, 201, 202 */
bool fw_sched_notify(fw_sched_t *s, uint8_t reason);
uint8_t fw_sched_next(const fw_sched_t *s, int64_t now_s);   /* 0 = nada agora */
void fw_sched_done(fw_sched_t *s, uint8_t reason, bool ok, int64_t now_s);
```

T4 (`fuota_crypto.h`):

```c
void fuota_aes128_encrypt_block(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);
void fuota_derive_mc_keys(const uint8_t gen_app_key[16], const uint8_t mc_addr_le[4],
                          const uint8_t mc_key_encrypted[16],
                          uint8_t mc_app_s_key[16], uint8_t mc_nwk_s_key[16]);
void fuota_mic_start(fuota_cmac_t *ctx, const uint8_t gen_app_key[16], uint16_t session_cnt, uint32_t package_len);
void fuota_mic_update(fuota_cmac_t *ctx, const uint8_t *data, size_t len);
void fuota_mic_finish(fuota_cmac_t *ctx, uint8_t mic[4]);
```

As assinaturas das tarefas 5 a 9 são fechadas no brief de cada uma, depois da revisão da tarefa
anterior, e entram nesta seção no mesmo commit.

## Tarefas

### Fase A — relatório do fPort 4 (4 variantes) → PR 1 para `main_dev`

- [x] **T1 — Contrato.** `fw_contract.{h,c}`, cópia dos vetores, `gen_vetores.py`,
  `test_fw_contract.c`, `Makefile` de host com 2 testes. Pronto quando: os 5 relatórios e os 2
  cabeçalhos dos vetores batem byte a byte; cabeçalho inválido devolve o erro certo em cada campo.
- [x] **T2 — RadioLib 7.6.0.** `main/idf_component.yml` + `dependencies.lock`. **No lock só a
  RadioLib muda:** `led_strip` fica em 3.0.3 e `littlefs` em 1.20.3 (o `littlefs` lê a partição
  `userdata` das placas em campo; subir a versão dele é outra decisão). Pronto quando: o diff do
  lock tem só a entrada da RadioLib e o `manifest_hash`, as 4 variantes buildam
  (`./build.sh build <sku>`) e o tamanho do binário é anotado no relatório. Feito em `b81f034`:
  `4mb_standard` 1.293.888 B, `4mb_thermocouple` 1.299.296 B, `2mb_standard` 1.292.752 B,
  `2mb_headless` 418.464 B.
- [x] **T3 — Relatório.** `fw_report.{h,c}`, `fw_sched.{h,c}`, task no `main.c`, porta de leitura
  recusando as reservadas (carga do arquivo, setter e `POST /api/lorawan/config`). Envio que falha
  repete em 1 min; depois de 5 falhas seguidas, em 1 h. Pronto quando: build das 4 variantes;
  testes de host da variante, das portas e da agenda; na serial, uma linha `FWREP` com motivo,
  resultado e `digest8` (sem chave). Feito em `575b333` (depois do rebase sobre o PR 35):
  `4mb_standard` 1.301.536 B, `4mb_thermocouple` 1.306.960 B, `2mb_standard` 1.300.432 B
  (75.824 B livres no slot), `2mb_headless` 427.712 B. A linha `FWREP` na serial fica para a
  bancada.

### Fase B — FUOTA (variantes de 4 MB) → PR 2 para `main_dev`

- [ ] **T4 — Chaves e MIC.** `fuota_crypto`, `aes128_host.c`. Pronto quando: `McKey`, `McAppSKey`,
  `McNwkSKey`, `DataBlockIntKey` e o MIC `1fb42c42` do pacote de 1100 B saem iguais aos vetores.
- [ ] **T5 — TS005 e TS004 (comandos).** Leitura do `McGroupSetupReq`, `McClassCSessionReq`,
  `FragSessionSetupReq` e montagem das respostas, contra os 3 comandos reais dos vetores.
- [ ] **T6 — Decodificador de redundância.** Vetores gerados por um porte em Python do
  `fragmentation/v2.rs` do ChirpStack 4.17 (`608-666`). Pronto quando: remonta o pacote de 1100 B
  e um de 78 KB com perdas de 0, 1, N e N+1 fragmentos (o último tem de falhar limpo).
- [ ] **T7 — Região de flash e estado.** `fuota_store`: apagar, gravar, ler por endereço; guarda
  de sobreposição com a tabela; `sess_cnt` e `pending` no NVS.
- [ ] **T8 — Classe C e sessão.** `lorawan_multicast_start/stop`, `lorawan_poll_class_c`, filas
  dos callbacks, respostas no fPort 200/201, descriptor e `SessionCnt`, fim de sessão (resultado
  7), leitura a cada 5 min durante a sessão.
- [ ] **T9 — Aplicação e confirmação.** `fuota_apply` (MIC → cabeçalho → digest base → patch →
  tamanho e digest alvo → reinício) e a regra dos 10 min (confirma + motivo 3, ou rollback +
  motivo 4/6). Ajuste no `health_monitor`.
- [ ] **T10 — Documentação e fechamento.** `docs/FUOTA.md` reescrito, `CLAUDE.md`, workflow de
  testes de host, build das 4 variantes, roteiro de bancada.

### Bancada (com o Felipe, depois do PR 2)

1. Placa de bancada gravada por USB com a build de `main_dev`; conferir o relatório motivo 1 no
   portal (coluna Firmware).
2. Campanha real pelo portal para essa placa: termina em `atualizado`.
3. Falha provocada 1: campanha com base errada → `WrongDescriptor`, relatório 4/2.
4. Falha provocada 2: gateway desligado no meio → relatório 4/7.

## Ordem e dependências

T1 → T2 → T3 (PR 1). T4, T5, T6 dependem só de T1. T7 é independente. T8 depende de T2, T4, T5,
T6, T7. T9 depende de T3, T7, T8. Execução em série, um subagente por vez (o modelo local atende
um pedido de cada vez).

## Riscos

- **Classe C multicast em DR10 (SF10/500 kHz) no SX1276 nunca rodou nesta placa.** Só a bancada
  prova. Por isso T8 termina com um roteiro de serial para a bancada antes de T9 ser despachada.
- **PR 35 (alarmes) já está em `main_dev`** (merge `93bb60b`, 14/12/2026) e o FUOTA foi
  rebaseado por cima. A lista de fPorts reservados é uma só, a de 7 portas do contrato
  (`fw_port_is_reserved`); a `alarm_sync_port_reserved` (5 portas) saiu. O `uplink_task` do PR 35
  já manda evento de alarme no fPort 3 fora do ciclo de leitura: é nele que a T8 pendura a regra
  "durante a sessão, 1 leitura a cada 5 min e os alarmes continuam". A bancada do PR 35 (passos
  2 a 9) continua pendente e é gate da promoção `main_dev → main`, que é do Felipe.
- **Tamanho do binário.** Slot de 1.703.936 B; cada tarefa anota o tamanho da `4mb_standard`.
