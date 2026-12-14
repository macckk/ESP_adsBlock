# Solução de problemas

## Sumário

- [Gravação (upload)](#gravação-upload)
- [WiFi e portal de configuração](#wifi-e-portal-de-configuração)
- [O painel não abre](#o-painel-não-abre)
- [Os aparelhos não usam o ESP32](#os-aparelhos-não-usam-o-esp32)
- [Um site ou app parou de funcionar](#um-site-ou-app-parou-de-funcionar)
- [O DNS de origem está "na reserva"](#o-dns-de-origem-está-na-reserva)
- [Esqueci a senha do painel](#esqueci-a-senha-do-painel)
- [Ainda aparecem anúncios](#ainda-aparecem-anúncios)
- [O teste com nslookup mostra IP real para um domínio que deveria estar bloqueado](#o-teste-com-nslookup-mostra-ip-real-para-um-domínio-que-deveria-estar-bloqueado)
- [Erros ao atualizar a lista grande](#erros-ao-atualizar-a-lista-grande)
- [O ESP32 reinicia sozinho](#o-esp32-reinicia-sozinho)
- [Sem hora / histórico parado](#sem-hora--histórico-parado)
- [Lentidão](#lentidão)
- [Restaurar de fábrica](#restaurar-de-fábrica)
- [Como reportar um problema](#como-reportar-um-problema)

---

## Gravação (upload)

**`Could not open COMx, the port is busy or doesn't exist` / `Acesso negado`**
Outro programa está usando a porta serial: feche o monitor serial (`pio device monitor`, Arduino IDE, PuTTY…) e
tente de novo. Se a porta não existe, instale o driver do conversor USB-serial da sua placa (**CP210x** ou **CH340**)
e troque o cabo por um que transmita dados.

**O `install.py` não acha a porta** — rode `python install.py --list`. Se nada aparecer: use um cabo USB de dados, instale o driver do chip (CP210x ou CH340) e, no Linux, adicione seu usuário ao grupo `dialout`. Com `Failed to connect`, segure **BOOT** durante o `Connecting...` ou use `--baud 115200`.

**Trava em `Connecting......`**
Segure o botão **BOOT** da placa, rode o upload e solte quando começar a gravar. Em algumas placas é preciso também
apertar **EN/RST** uma vez.

**Várias portas seriais**
Indique a certa: `pio run -t upload --upload-port COM6` (Windows) ou `--upload-port /dev/ttyUSB0` (Linux).

**Ver o que o ESP32 escreve**
`pio device monitor` (115200 baud). Abrir a porta pode reiniciar a placa; é normal.

## WiFi e portal de configuração

**A rede `ADS-Block-Setup` não aparece**
- O ESP32 só cria o portal quando **não consegue** conectar à rede salva (ou nunca foi configurado). Se ele já conectou,
  o portal não abre; para forçá-lo, ligue o ESP32 **segurando BOOT por 3 s** (apaga o WiFi salvo).
- O ESP32 usa **só 2,4 GHz**. Redes 5 GHz não aparecem. Se o roteador unifica as bandas, separe-as ou use um
  nome de rede distinto para 2,4 GHz.

**O portal não abre sozinho depois de conectar à rede `ADS-Block-Setup`**
Abra `http://192.168.4.1` manualmente. Alguns celulares precisam de dados móveis desligados para abrir o portal cativo.

**Errei a senha do WiFi**
O portal reaparece quando a conexão falha. Ou segure BOOT por 3 s ao ligar para reconfigurar.

**O portal fechou**
Ele expira em 5 minutos e o ESP32 reinicia para tentar de novo; basta reconectar à `ADS-Block-Setup`.

**Qual é o IP do ESP32?**
Monitor serial (`Conectado. Use este IP como DNS: ...`), ou a lista de aparelhos/DHCP do roteador (nome `esp32-xxxxxx`).

## O painel não abre

1. Confirme o IP (veja acima) e que seu aparelho está **na mesma rede**.
2. `ping <ip-do-esp32>`. Se responde ao ping mas a página não abre, o ESP32 pode estar ocupado ou reiniciando:
   espere alguns segundos. Se persistir, veja [O ESP32 reinicia sozinho](#o-esp32-reinicia-sozinho).
3. Use `http://` (não `https://`): o painel não tem TLS.
4. `adsblock.local` não abre? Use o IP. O nome depende de mDNS (Windows 10+, macOS, iOS e a maioria dos Linux); alguns Android e redes com isolamento de clientes não resolvem.
4. O IP mudou? Reserve o IP no roteador ([guia](roteador.md#passo-1-fixar-o-ip-do-esp32)).

## Os aparelhos não usam o ESP32

- O aparelho só adota o novo DNS quando **renova o DHCP**: desligue e ligue o WiFi (ou `ipconfig /release` + `/renew`).
- Confirme que mudou o **DNS do DHCP da LAN**, não o DNS da WAN ([guia](roteador.md#passo-2-mudar-o-dns-entregue-pelo-dhcp)).
- O aparelho tem DNS fixo, **DNS privado/seguro**, VPN ou *Private Relay*? Veja
  [por que alguns anúncios ainda passam](roteador.md#por-que-alguns-anúncios-ainda-passam).
- Abra a tabela **Clientes** do painel: se o aparelho nunca aparece, ele não está consultando o ESP32.

## Um site ou app parou de funcionar

Foi provavelmente um domínio bloqueado que era necessário (login social, link de e-mail, carrinho, vídeo…).

1. Abra o painel e olhe **Últimos bloqueados** logo depois de reproduzir o problema.
2. Clique em **Liberar** no domínio suspeito (libera também os subdomínios).
3. Repita se necessário. Um site pode precisar de mais de um domínio.

Se o problema sumir ao **desligar o roteador do ESP32** (voltando o DNS ao automático), confirma-se que é bloqueio.

## O DNS de origem está "na reserva"

O painel avisa em **DNS de origem** quando o servidor principal parou de responder a 4 consultas seguidas e o ESP32 passou para a reserva.
Ele tenta o principal de novo a cada 5 minutos. Se o aviso volta sempre, o provedor pode estar bloqueado na sua rede: escolha outro na mesma caixa.

## Esqueci a senha do painel

Segure o botão **BOOT** (GPIO0) por 3 segundos ao ligar o ESP32. Isso apaga a senha **e o WiFi** (vai reabrir o portal `ADS-Block-Setup`).
Listas e histórico na flash são mantidos. Se aparecer `429`, houve 5 tentativas erradas: aguarde 1 minuto.

## Ainda aparecem anúncios

- Anúncios do **mesmo domínio** do conteúdo (YouTube, alguns apps) não podem ser bloqueados por DNS.
- Desligue o **DNS seguro/DoH** do navegador (a v1.1.0 já bloqueia os provedores conhecidos; um provedor novo ou um IP fixo ainda passa), o **Private Relay** do iCloud e o **DNS privado** do Android.
- Veja **Últimos bloqueados**: se o domínio do anúncio não aparece, ele não está nas listas. Adicione em
  **Bloquear domínio** ou use uma lista maior.
- Cache do navegador/app: reinicie o app ou limpe o cache.

## O teste com nslookup mostra IP real para um domínio que deveria estar bloqueado

Antes de concluir que o bloqueio falhou, saiba que alguns **antivírus** (ex.: Avast) instalados no PC interceptam
consultas DNS e **respondem por conta própria**, sem a consulta chegar ao ESP32 (às vezes até para um IP que nem
existe). O sinal é o **contador de consultas do painel não subir** durante o teste.

- Teste a partir de um **celular** (sem antivírus) ou de outro computador.
- No PC, domínios **com subdomínio** (`ads.doubleclick.net`, não `doubleclick.net`) e consultas que não têm resposta
  positiva tendem a chegar ao ESP32; domínios "limpos" com resposta válida costumam ser interceptados.
- Use `python tools/dns_query.py <ip-do-esp32> <nome>` e confira o contador do painel.

## Erros ao atualizar a lista grande

A mensagem aparece na seção **Lista grande (hosts)** do painel.

| Mensagem | Causa provável | O que fazer |
|---|---|---|
| `Erro HTTP -1 (connection refused) tls='… Memory allocation failed'` | Pouca memória para a conexão TLS | Reinicie o ESP32 e tente de novo; se persistir, abra uma issue com o log |
| `Erro: certificado do site nao reconhecido` | O site usa uma autoridade certificadora que não está no firmware, ou alguém está interceptando a conexão | Use uma URL do GitHub ou do jsDelivr |
| `Erro HTTP 404` / outro código | URL errada ou lista removida | Confira a URL no navegador |
| `Erro HTTP -1` com outra mensagem TLS | Sem internet, DNS fora ou o servidor recusou | Verifique a conexão; teste outra URL |
| `Erro: flash cheia` | A lista não cabe (limite prático ~100 mil domínios) ou há histórico demais | Use uma lista menor; apague o histórico diário; veja o [orçamento de flash](arquitetura.md#memória-e-flash-orçamento) |
| `Erro: lista vazia/invalida` | A URL não devolve uma lista no formato esperado | Use formato *hosts* ou um domínio por linha |
| `Erro: lista grande demais` | Mais de 64 blocos de 12 mil entradas | Use uma lista menor |
| `Erro: memoria/arquivo na ordenacao` ou `…na juncao` | Falta de memória ou de espaço | Reinicie e tente de novo |
| (a página só mostra "Baixando…" por muito tempo) | Download lento | Normal até ~1 min; se passar de 5 min, reinicie |

Se a atualização falhar, **a lista anterior continua valendo** (ela só é trocada no final).

## O ESP32 reinicia sozinho

O painel mostra o **motivo do último reinício** em *Histórico e sistema*:

| Motivo | O que significa | O que fazer |
|---|---|---|
| ligado na energia | Reinício normal (queda de luz, reset manual) | — |
| **QUEDA DE TENSÃO** (brownout) | Alimentação fraca | Use uma fonte de 5 V/1 A+ de qualidade e um cabo USB curto e bom |
| **PANICO (crash do programa)** | Erro no firmware | Colete o log (abaixo) e abra uma issue |
| watchdog (interrupção/tarefa) | Algo travou | Colete o log e abra uma issue |
| reinício por software | O firmware pediu reinício (ex.: portal de WiFi expirou sem conectar) | Veja a seção de WiFi |

Para ver a causa de um crash, abra o monitor serial **antes** de acontecer (`pio device monitor`) e guarde as linhas
que começam com `Guru Meditation Error` / `Backtrace:`. Com o arquivo `.elf` do build, os endereços podem ser traduzidos:

```bash
pio run
~/.platformio/packages/toolchain-xtensa-esp32/bin/xtensa-esp32-elf-addr2line -pfiaC -e .pio/build/esp32dev/firmware.elf <endereços do Backtrace>
```

## Sem hora / histórico parado

- O horário vem do NTP (`pool.ntp.org` / `time.google.com`) e **depende do DNS**: o próprio ESP32 usa o DNS do DHCP, que é
  ele mesmo; isso funciona, mas se o DNS de origem (`1.1.1.1`) estiver inacessível, não há hora.
- Sem hora, o histórico não conta e a página mostra "sem hora (NTP)". Normalmente resolve em segundos após conectar.
- Roteador bloqueando UDP/123 (NTP) impede a sincronização.
- Ao reiniciar, até 10 minutos de contagem podem ser perdidos (a gravação é a cada 10 min). **Salvar agora** força.

## Lentidão

- Veja os **tempos médios no ESP32** (cartão do topo): bloqueio deve ficar em poucos ms; encaminhamento em dezenas de ms
  (depende do DNS de origem e da internet).
- Sinal WiFi fraco (veja dBm no card): aproxime o ESP32 do roteador ou use uma placa com antena externa.
- Medidas feitas **no PC** são distorcidas por antivírus e pelo WiFi; use os números do painel.
- Um ESP32 só atende DNS; **não** deixa a navegação mais lenta, pois o tráfego de dados não passa por ele.

## Restaurar de fábrica

Apaga **tudo** (WiFi, listas, histórico, lista grande) e regrava o firmware:

```bash
pio run -t erase       # apaga a flash inteira
pio run -t upload      # regrava o firmware
```

Para apagar só o WiFi: ligue segurando **BOOT** por 3 s. Para apagar só o histórico: botão **Apagar histórico diário**.

## Como reportar um problema

Abra uma *issue* informando:

1. Placa/chip (o card do painel mostra o modelo) e versão do PlatformIO (`pio --version`).
2. O **motivo do último reinício** e a **memória livre mínima** (em *Histórico e sistema*).
3. O que você fez e o que esperava ver; a mensagem de erro da seção **Lista grande**, se for o caso.
4. O log serial (115200) do momento do problema, especialmente `Guru Meditation`/`Backtrace`.
5. Modelo do roteador, se o problema for de configuração.

**Não publique** IPs, MACs, nomes de aparelhos ou do WiFi que você não queira expor.
