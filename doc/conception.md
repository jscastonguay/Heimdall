# Conception

Heimdall est une application Zephyr pour NUCLEO-H753ZI. `main.c` orchestre
l'initialisation des composants, puis interroge le bouton toutes les 50 ms.
Les composants sont séparés selon leur responsabilité :

| Module | Responsabilité |
| --- | --- |
| `src/main.c` | Séquence de démarrage et boucle d'exécution |
| `src/io.c` | Initialisation et gestion des entrées/sorties GPIO |
| `src/network.c` | Interface réseau, DHCP, IPv4 statique et changements asynchrones |
| `src/network_config.c` | Décodage JSON et validation des paramètres IPv4 |
| `src/storage.c` | Encapsulation de ZMS pour le nom et la configuration réseau |
| `src/device_name.c` | État du nom et synchronisation avec le stockage |
| `src/web.c` | Page embarquée et handlers HTTP |
| `src/app_settings.h` | Modèle des paramètres réseau partagés |
| `src/version.h` | Chaîne de version intégrée à la page lors de la compilation |

## Démarrage

1. `storage_init()` monte la zone ZMS. Une zone vierge est initialisée par ZMS.
2. `io_init()` configure `sw0` et `led0`.
3. `device_name_init()` restaure le nom ou conserve la valeur par défaut
   `Heimdall`.
4. `network_init()` restaure la configuration réseau, ou utilise DHCP par
   défaut, puis configure l'interface Ethernet.
5. `web_start()` démarre le serveur HTTP.

Les erreurs d'initialisation sont retournées au point d'appel et empêchent le
démarrage incomplet de l'application.

## API HTTP

| Méthode | Route | Fonction |
| --- | --- | --- |
| `GET` | `/` | Page HTML et version de l'application |
| `GET` | `/api/state` | État de l'entrée et de la sortie |
| `POST` | `/api/output` | Commande de sortie, corps `0` ou `1` |
| `GET` | `/api/name` | Lire le nom au format JSON |
| `POST` | `/api/name/config` | Sauvegarder le nom, corps `{"name":"..."}` |
| `GET` | `/api/network` | Lire le mode, la configuration et l'état réseau |
| `POST` | `/api/network/config` | Demander DHCP ou une configuration IPv4 statique |

Le nom doit contenir de 1 à 32 octets et est persisté avant la mise à jour de
l'état en mémoire. Un changement réseau est appliqué de façon asynchrone; il
n'est persisté qu'après application réussie. En cas d'échec de sauvegarde,
l'application tente de restaurer la configuration précédente.

Le serveur HTTP est sans authentification ni chiffrement : l'utiliser
uniquement sur un réseau de confiance.
