# Changelog

## v1.3.1

- A versão do firmware aparece no rodapé do painel (e no monitor serial, ao ligar).

## v1.3.0

- **Correção de travamento (também na v1.2.0):** a segunda atualização da lista depois de ligar podia reiniciar o ESP32
  (defeito no fechamento do `WiFiClientSecure`, que fechava o arquivo da lista aberta).
- **Ordenação com pouca memória:** o bloco de ordenação encolhe se a RAM estiver fragmentada.
- **Lista baixada sozinha** em um ESP32 sem lista grande (tenta de novo a cada 15 min se falhar).
- **Certificado HTTPS conferido** no download da lista (raízes em `src/certs.h`). URLs de outras autoridades são recusadas.
- **[Instalador pelo navegador](https://macckk.github.io/ESP_adsBlock/)** (Chrome/Edge), publicado no GitHub Pages.
- Guia do roteador: atenção ao DHCP com IPv6.
- Firmware: ~94% da partição de aplicação (+15 KB).

## v1.2.0

- **mDNS:** painel também em `http://adsblock.local/`.
- **DNS de origem à escolha** (Cloudflare, Google, Quad9) com **reserva automática** após 4 consultas sem resposta; volta ao principal após 5 min.
- **Pausar o bloqueio** por 10/30 min (e retomar) pelo painel.
- **Gráfico "Hoje, por hora"** (consultas e bloqueadas); as contagens por hora são gravadas no arquivo do dia (linha `H`).
- **Atualização semanal automática** da lista grande (opcional, 4h; tenta de novo no dia seguinte se falhar).
- Cartão do ESP com nome mDNS, tempo ligado e motivo do último reinício.
- GitHub Actions compilando a cada push e modelos de issue.
- Firmware: ~92,5% da partição de aplicação (+37 KB, quase todo do mDNS).
- Testado no ESP32: pausa, troca de DNS (incluindo a reserva com o principal inalcançável), atualização automática completa (87.678 domínios),
  mDNS (ping `adsblock.local`), persistência do gráfico após reinício. Não testado: o gatilho das 4h em si (o teste usou uma versão sem a restrição de horário).

## v1.1.0

- **Senha opcional do painel** (usuário `admin`, HTTP Basic): definida no portal de WiFi ou no banner do painel; trocar/remover em *Histórico e sistema*.
  POST de outra origem é recusado (CSRF), 5 erros seguidos bloqueiam por 1 minuto, BOOT por 3 s ao ligar apaga senha e WiFi.
- **Mitigação de DoH:** bloqueio dos nomes de ~28 provedores de DNS sobre HTTPS e NXDOMAIN para `use-application-dns.net`,
  `mask.icloud.com` e `mask-h2.icloud.com`.
- Capturas do painel (escuro, claro, celular) e foto da placa no README.
- Firmware: ~89,6% da partição de aplicação.
- Não testado: portal de WiFi com o campo de senha (só compilado), comportamento em aparelhos Apple, virada de dia à meia-noite.

## v1.0.0

Primeira versão pública: bloqueio DNS, WiFiManager, lista StevenBlack em hashes, painel web, histórico diário, instalador.
