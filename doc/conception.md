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
| `src/mqtt_config.c` | Valeurs par défaut, validation et décodage JSON MQTT |
| `src/mqtt_client.c` | Client MQTT, transport TLS, publication et commandes |
| `src/storage.c` | Encapsulation de ZMS pour le nom, réseau et MQTT |
| `src/device_name.c` | État du nom et synchronisation avec le stockage |
| `src/web.c` | Page embarquée et handlers HTTP, incluant la configuration MQTT |
| `src/app_settings.h` | Modèle des paramètres réseau partagés |
| `src/version.h` | Chaîne de version intégrée à la page lors de la compilation |

## Démarrage

1. `storage_init()` monte la zone ZMS. Une zone vierge est initialisée par ZMS.
2. `io_init()` configure `sw0` et `led0`.
3. `device_name_init()` restaure le nom ou conserve la valeur par défaut
   `Heimdall`.
4. `network_init()` restaure la configuration réseau, ou utilise DHCP par
   défaut, puis configure l'interface Ethernet.
5. `mqtt_service_init()` restaure la configuration MQTT et démarre son thread.
   Sans hôte de broker, le client reste inactif.
6. `web_start()` démarre le serveur HTTP.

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
| `GET` | `/api/mqtt` | Lire les paramètres MQTT non secrets et l'état de connexion |
| `POST` | `/api/mqtt/config` | Valider, sauvegarder et appliquer les paramètres MQTT |

Le nom doit contenir de 1 à 32 octets et est persisté avant la mise à jour de
l'état en mémoire. Un changement réseau est appliqué de façon asynchrone; il
n'est persisté qu'après application réussie. En cas d'échec de sauvegarde,
l'application tente de restaurer la configuration précédente.

Le serveur HTTP est sans authentification ni chiffrement : l'utiliser
uniquement sur un réseau de confiance.
La pile du thread HTTP est configurée à 16 Kio pour permettre le traitement des
handlers MQTT et de leurs structures de configuration, incluant le certificat
CA PEM. La pile du thread principal est de 8 Kio; le diagnostic matériel avait
montré un dépassement de sa taille précédente de 3 Kio pendant l'initialisation
de l'application et du réseau.

## Client MQTT

Pour les étapes de configuration et l'utilisation des formats JSON, consulter
le [guide d'utilisation MQTT](utilisation-mqtt.md).

Le client utilise MQTT 3.1.1 sur IPv4. Son thread est séparé de la boucle
principale; il gère les reconnexions, la notification des changements et les
publications périodiques. La publication d'état est envoyée immédiatement à la
connexion puis à chaque échéance configurée, et après détection d'un changement
de l'entrée discrète (la boucle principale échantillonne l'entrée toutes les
50 ms). Le JSON publié sur le topic d'état est `{"input":true}` ou
`{"input":false}`. Les commandes acceptées sur le topic de commande sont
`{"output":true}` et `{"output":false}`.

La page permet de configurer l'hôte et le port, l'identifiant client, le nom
d'utilisateur et le mot de passe, les deux topics, QoS (0 à 2), le keepalive,
la période (0 ou 1 à 86400 secondes), la session propre, la conservation
(retain) de l'état, TLS et son certificat CA PEM. Les valeurs par défaut sont
TLS désactivé avec le port 1883, un keepalive de 30 secondes et une période de
10 secondes. Si TLS est activé, le port standard proposé devient 8883. MQTT ne
fixe pas de valeur par défaut pour le keepalive; l'application retient 30
secondes, valeur qui reste configurable.

Une période de 0 désactive seulement les publications périodiques : l'état est
toujours publié à la connexion et après une détection de changement d'entrée.
Un hôte vide désactive entièrement le client. TLS est désactivé par défaut;
activer TLS pour chiffrer et authentifier le transport, puis fournir un
certificat CA. La connexion TLS utilise la vérification du pair et le nom de
l'hôte pour SNI. MQTT sur TCP sans TLS n'assure pas la confidentialité ni
l'authenticité du transport. Quand l'utilisateur bascule TLS, le port est
ajusté entre 8883 et 1883 seulement si la valeur actuelle est l'un de ces ports
standards; un port personnalisé est préservé.

L'API GET n'expose ni le mot de passe ni le contenu du certificat; elle indique
seulement leur présence. Lors d'une mise à jour, les champs secrets vides les
conservent, à moins que l'option correspondante d'effacement soit activée.
L'API HTTP n'est pas protégée et les paramètres MQTT, incluant les secrets,
sont stockés en clair dans la flash : réserver l'accès à un réseau de confiance.

Exemple de configuration avec TLS activé (les champs booléens sont transmis en
entiers `0`/`1` par l'interface web) :

```json
{
  "broker_host": "mqtt.example.net",
  "port": 8883,
  "client_id": "heimdall",
  "username": "device",
  "password": "",
  "status_topic": "heimdall/status",
  "command_topic": "heimdall/command",
  "qos": 1,
  "keepalive_seconds": 30,
  "publish_period_seconds": 10,
  "tls_enabled": 1,
  "ca_certificate": "",
  "clean_session": 1,
  "retain_status": 0,
  "clear_password": 0,
  "clear_ca_certificate": 0
}
```
