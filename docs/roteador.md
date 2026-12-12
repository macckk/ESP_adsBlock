# Configurar o roteador

Para a rede inteira ser protegida, o **roteador deve entregar o IP do ESP32 como servidor DNS** aos aparelhos (pelo
DHCP). Este guia é genérico, porque cada marca tem menus diferentes, e traz um exemplo real.

## Sumário

- [Antes de começar](#antes-de-começar)
- [Passo 1: fixar o IP do ESP32](#passo-1-fixar-o-ip-do-esp32)
- [Passo 2: mudar o DNS entregue pelo DHCP](#passo-2-mudar-o-dns-entregue-pelo-dhcp)
- [Passo 3: renovar os aparelhos](#passo-3-renovar-os-aparelhos)
- [Passo 4: conferir](#passo-4-conferir)
- [Exemplo: ZTE ZXHN H199A](#exemplo-zte-zxhn-h199a)
- [Como desfazer](#como-desfazer)
- [Alternativas](#alternativas)
- [Por que alguns anúncios ainda passam](#por-que-alguns-anúncios-ainda-passam)
- [Cuidados](#cuidados)

## Antes de começar

- O ESP32 precisa estar **conectado ao WiFi** e com o painel acessível (`http://<ip-do-esp32>/`).
- Anote o **IP** e o **MAC** dele (aparecem no card do painel e na lista de aparelhos do roteador).
- Descubra o endereço do roteador (geralmente `192.168.0.1` ou `192.168.1.1`; no Windows: `ipconfig` → "Gateway padrão").
- Saiba **desfazer** a mudança (seção [Como desfazer](#como-desfazer)) antes de aplicar.

## Passo 1: fixar o IP do ESP32

Se o IP do ESP32 mudar, **a casa toda perde o DNS**. No roteador, procure por **Reserva de endereço DHCP**,
*Static lease*, *Address reservation* ou *Vincular IP ao MAC* e reserve o IP atual para o MAC do ESP32.

Dica: se o IP atual estiver dentro da faixa do DHCP, a reserva evita que outro aparelho o receba quando o ESP32
estiver desligado.

## Passo 2: mudar o DNS entregue pelo DHCP

Procure, nas configurações de **LAN / Rede local / Servidor DHCP**, o campo **DNS primário** (às vezes "Servidor DNS
do DHCP" ou "DNS da LAN") e coloque o **IP do ESP32**.

- **Não** altere o DNS da **WAN/Internet**: é outra tela, usada pelo próprio roteador.
- Deixe o **DNS secundário vazio**. Se você colocar outro (como `1.1.1.1`), os aparelhos usam os dois sem ordem
  fixa e parte dos anúncios passa. A contrapartida é que, com o secundário vazio, o ESP32 desligado = sem DNS.
  Se o roteador **exigir** um valor, repita o IP do ESP32.
- Muitos roteadores de operadora escondem essa opção. Nesse caso: configure o DNS **em cada aparelho** ou use um
  roteador que permita.

> **Atenção ao DHCP com IPv6.** Alguns roteadores também entregam, por IPv6, o DNS da operadora. Os aparelhos usam
> esse DNS e ignoram o ESP32: os anúncios passam, mesmo com o DNS IPv4 configurado certo. No Windows, confira em
> `ipconfig /all` se há algum servidor DNS IPv6. Se houver, desative o DHCP IPv6 (ou o DNS IPv6) da rede local no
> roteador e reconecte os aparelhos.

## Passo 3: renovar os aparelhos

Cada aparelho só adota o novo DNS quando **renova o DHCP**. O tempo de concessão costuma ser de horas (por exemplo 24 h).
Para acelerar: desligue e ligue o WiFi do aparelho ou, no Windows:

```powershell
ipconfig /release
ipconfig /renew
```

Linux/macOS: reconecte à rede ou reinicie a interface de rede.

## Passo 4: conferir

- **No aparelho:** o servidor DNS deve ser o IP do ESP32 (`ipconfig /all` no Windows; configurações do WiFi no celular).
- **No painel** do ESP32: a tabela **Clientes** deve listar o aparelho e o contador de consultas deve subir.
- **Teste de bloqueio:** consulte um domínio de anúncio **com subdomínio** e veja `0.0.0.0`:

  ```bash
  nslookup ads.doubleclick.net <ip-do-esp32>
  python tools/dns_query.py <ip-do-esp32> ads.doubleclick.net
  ```
  (veja por que usar um subdomínio em [solução de problemas](solucao-de-problemas.md#o-teste-com-nslookup-mostra-ip-real-para-um-domínio-que-deveria-estar-bloqueado))
- Abra um site com muitos anúncios em um **celular** (o teste mais confiável) e confira **Últimos bloqueados**.

## Exemplo: ZTE ZXHN H199A

Testado neste modelo (roteador de operadora). Menu **Rede local → Servidor DHCP**:

1. Em **Ligação DHCP** (*DHCP binding*): adicione o **MAC** do ESP32 com o **IP** desejado e aplique.
2. Em **Servidor DHCP**, ponha **ISP DNS = Desligado**. Ao desligar, aparecem os campos de **DNS primário** e
   **secundário**.
3. **DNS primário** = IP do ESP32; **secundário** vazio (ou repetido, se o firmware exigir).
4. Clique em **Aplicar** e renove o DHCP nos aparelhos.

Outros modelos seguem lógica parecida; os nomes dos menus variam. Contribuições com guias de outras marcas são
bem-vindas (veja [CONTRIBUTING.md](../CONTRIBUTING.md)).

## Como desfazer

1. No roteador, volte o **DNS do DHCP** ao automático (no ZTE, **ISP DNS = Ligado**) ou apague o DNS primário.
2. Salve e renove o DHCP nos aparelhos.

Se a internet "sumiu" por causa do ESP32 (desligado, travado ou trocou de IP), **este é o caminho de emergência**. Dá para
acessar o painel do roteador pelo IP dele mesmo sem DNS.

## Alternativas

- **Por aparelho:** em vez do roteador, configure o DNS manualmente só nos aparelhos que você quer proteger
  (útil para testar antes de mudar a casa toda).
- **Redirecionar a porta 53 no roteador:** em roteadores com OpenWrt, MikroTik, pfSense etc. dá para redirecionar
  *toda* consulta DNS (porta 53) para o ESP32, inclusive de aparelhos com DNS fixo. Roteadores comuns não têm isso.
- **ESP32 como roteador/NAT (não recomendado):** faria todo o tráfego passar pelo chip, limitando a velocidade a
  algumas dezenas de Mbps no máximo e exigindo um build especial do ESP-IDF. O bloqueio por DNS não precisa disso.

## Por que alguns anúncios ainda passam

O DNS só enxerga **nomes**. Passam:

- Anúncios servidos do **mesmo domínio** do conteúdo (ex.: vídeo e anúncio do YouTube).
- Aparelhos/navegadores com **DNS próprio**:
  - **Chrome / Edge / Firefox:** *DNS seguro* / *DNS sobre HTTPS* → desligue em Configurações → Privacidade e segurança → Segurança. Desde a v1.1.0 o ESP32 bloqueia os nomes dos provedores de DoH e manda o sinal que faz o Firefox desligar o DoH; se mesmo assim passar, desligue manualmente.
  - **iPhone:** *iCloud Private Relay* e *Endereço Wi-Fi privado* podem contornar o DNS (o ESP32 já responde NXDOMAIN a `mask.icloud.com`, que a Apple define como sinal para desligar o Relay na rede; não foi possível testar em aparelho Apple).
  - **Android:** *DNS privado* (Configurações → Rede) → coloque em "Automático" ou "Desativado".
  - **TVs, Chromecast, consoles** com DNS fixo (ex.: `8.8.8.8`).
  - **VPNs** que impõem o próprio DNS.
- Domínios que **não estão** nas listas. Veja **Últimos bloqueados** e adicione o que faltar em *Bloquear domínio*.

## Cuidados

- **Ponto único de falha.** ESP32 desligado ou travado = sem resolução de nomes para quem o usa. Alimente-o
  por uma fonte confiável (e, se quiser, um no-break pequeno).
- Avise as outras pessoas da casa: se um site ou app parar de funcionar, o motivo pode ser um bloqueio. A correção
  é rápida: **Liberar** o domínio no painel.
- Não exponha as portas **53** e **80** do ESP32 na internet.
