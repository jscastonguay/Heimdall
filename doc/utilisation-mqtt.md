# Guide d'utilisation MQTT

Ce guide décrit la configuration MQTT de Heimdall, les messages échangés et
quelques façons de les essayer. MQTT utilise IPv4 et MQTT 3.1.1.

## Configuration depuis la page web

1. Démarrer Heimdall et relever l'adresse IPv4 affichée dans la console.
2. Ouvrir `http://<adresse-ip-de-Heimdall>/` depuis un navigateur sur le même
   réseau.
3. Dans **Client MQTT**, saisir le nom d'hôte ou l'adresse IPv4 du broker, puis
   configurer les topics et les autres options.
4. Enregistrer. Heimdall sauvegarde la configuration dans ZMS avant de
   l'appliquer. L'état affiché indique si le broker est connecté et, le cas
   échéant, le dernier code d'erreur.

Un hôte de broker vide désactive MQTT. Le client réessaie de se connecter après
une erreur, avec un délai de 5 secondes. La résolution du nom d'hôte utilise
IPv4.

### Valeurs initiales

En l'absence de configuration MQTT sauvegardée, Heimdall utilise :

| Paramètre | Valeur |
| --- | --- |
| Broker | Vide (client désactivé) |
| Port | `1883` |
| TLS | Désactivé |
| Identifiant client | `heimdall` |
| Topics de statut et de commande | `heimdall/status` et `heimdall/command` |
| QoS | `0` |
| Période de publication | `10` secondes |
| Keepalive | `30` secondes |
| Session propre | Activée |
| Retain du statut | Désactivé |

Ces valeurs ne remplacent pas une configuration déjà enregistrée. Le port
standard passe de 1883 à 8883 quand TLS est activé dans le formulaire, et
inversement quand TLS est désactivé. Un port personnalisé n'est pas modifié.

## Statut publié

Heimdall publie l'état logique de l'entrée discrète sur le **topic de statut**.
Le message est un objet JSON avec un seul champ booléen `input` :

```json
{"input":true}
```

`true` signifie que l'entrée est active; `false` signifie qu'elle ne l'est pas.
La valeur est échantillonnée par l'application environ toutes les 50 ms.

Une publication est faite :

- à chaque connexion réussie au broker;
- lorsqu'un changement d'état de l'entrée est détecté;
- à chaque période configurée.

Mettre la période à `0` désactive uniquement les publications périodiques. Les
publications initiales et déclenchées par un changement d'entrée continuent.
Le paramètre **Retenir le dernier statut** active le drapeau MQTT retain; un
abonné qui se connecte plus tard peut alors recevoir le dernier état conservé
par le broker, qui peut être ancien si l'appareil est hors ligne.

Exemple pour écouter le statut avec Mosquitto, en connexion non chiffrée :

```sh
mosquitto_sub -h broker.local -p 1883 -t heimdall/status -v
```

## Commande de sortie

Heimdall s'abonne au **topic de commande** après connexion. Envoyer un objet
JSON contenant `output` avec une valeur booléenne JSON (pas une chaîne de
caractères ni un nombre) :

```json
{"output":true}
```

`true` active la sortie discrète (LED `led0` sur la carte); `false` la désactive.
Les payloads JSON ne contenant pas un booléen pour `output`, comme
`{"output":"true"}` ou `{"output":1}`, sont rejetés.

Exemple de commande avec Mosquitto :

```sh
mosquitto_pub -h broker.local -p 1883 \
  -t heimdall/command -m '{"output":true}'
```

Les topics de statut et de commande doivent être des topics MQTT ordinaires :
les caractères jokers `+` et `#` ne sont pas acceptés dans leur configuration.
Il est recommandé de choisir deux topics différents.

## QoS, session et authentification

- **QoS** (0, 1 ou 2) est utilisé à la fois pour les publications et
  l'abonnement aux commandes. QoS 0 est au plus une fois, QoS 1 au moins une
  fois, QoS 2 exactement une fois au niveau MQTT.
- **Keepalive** est transmis au broker, en secondes; Heimdall accepte une
  valeur de 10 à 65535.
- **Session propre** demande au broker de démarrer une session MQTT neuve à
  chaque connexion quand l'option est activée.
- **Identifiant client** doit être unique parmi les connexions simultanées au
  même broker.
- L'authentification par nom d'utilisateur et mot de passe est facultative.
  Elle ne chiffre pas à elle seule le trafic.

## TLS et protection des secrets

TLS est désactivé par défaut; le port 1883 transporte donc les messages sans
chiffrement ni authentification du broker. Pour protéger la connexion, activer
TLS, utiliser le port TLS du broker (généralement 8883) et fournir son
certificat d'autorité (CA) au format PEM. Heimdall vérifie le certificat du
broker et son nom d'hôte. Le certificat doit permettre de valider la chaîne de
confiance du serveur.

Les champs mot de passe et certificat CA sont masqués dans les réponses de
l'API web. Laisser le champ secret vide conserve la valeur enregistrée; cocher
la case d'effacement correspondante la supprime. Les paramètres et secrets sont
néanmoins stockés en clair dans la flash et la page web est servie sans HTTPS ni
authentification. Limiter l'accès à la page et au broker à un réseau de
confiance; TLS protège le transport MQTT, pas l'accès HTTP ni les données au
repos.

## API web MQTT

La page utilise ces routes :

| Méthode | Route | Description |
| --- | --- | --- |
| `GET` | `/api/mqtt` | Paramètres non secrets, indicateurs de présence des secrets, état de connexion et code d'erreur |
| `POST` | `/api/mqtt/config` | Validation, sauvegarde puis application de la configuration |

Dans le corps JSON de configuration, les options booléennes sont des entiers
`0` ou `1`. Les champs `password` et `ca_certificate` vides conservent les
secrets actuels; utiliser `clear_password: 1` ou `clear_ca_certificate: 1`
pour les effacer. La réponse GET n'inclut jamais leur contenu.
