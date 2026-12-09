# Changelog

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
