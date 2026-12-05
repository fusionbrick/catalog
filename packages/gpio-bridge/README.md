# GPIO bridge

Flash once, then drive pins from the Studio without writing code
(**Hardware → Ações → Novo controle de GPIO**).

| Control | What it does |
|---|---|
| `g<pin>` | on/off (digital output) |
| `p<pin>` | PWM, 0–100 % |

Only safe pins are exposed (no flash, boot-strapping, input-only or USB serial pins):

| Board | On/off | PWM |
|---|---|---|
| ESP32 | 2, 4, 5, 13, 14, 16–19, 21–23, 25–27, 32, 33 | same |
| Arduino Uno | D2–D13 | 3, 5, 6, 9, 10, 11 |
| Arduino Mega | D2–D13, D22–D31 | 2–13 |

A pin used as both `g` and `p` follows the last command. Nothing is wired by
default: confirm in the Studio what you connect to each pin.

## Movimento com expiração (ESP32)

A partir de 1.1.0, a placa anuncia `motion: lease-v1`. O monitor pode
enviar até quatro saídas GPIO juntas com uma validade fixa de 300 ms.
Inversões passam por zero e o temporizador do ESP32 para as saídas
mesmo se o celular ou o Pi deixar de enviar comandos. Arduino Uno e
Mega continuam usando os comandos individuais.
