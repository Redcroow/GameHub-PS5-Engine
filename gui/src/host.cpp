// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include <host.h>

#include <QSettings>

RegisteredHost::RegisteredHost()
        : target(static_cast<ChiakiTarget>(0)),
          rp_key_type(0)
{
	memset(rp_regist_key, 0, sizeof(rp_regist_key));
	memset(rp_key, 0, sizeof(rp_key));
}

RegisteredHost::RegisteredHost(const RegisteredHost &o)
	: target(o.target),
	ap_ssid(o.ap_ssid),
	ap_bssid(o.ap_bssid),
	ap_key(o.ap_key),
	ap_name(o.ap_name),
	server_mac(o.server_mac),
	server_nickname(o.server_nickname),
	rp_key_type(o.rp_key_type),
	console_pin(o.console_pin)
{
	memcpy(rp_regist_key, o.rp_regist_key, sizeof(rp_regist_key));
	memcpy(rp_key, o.rp_key, sizeof(rp_key));
}

RegisteredHost::RegisteredHost(const ChiakiRegisteredHost &chiaki_host)
	: server_mac(chiaki_host.server_mac)
{
	target = chiaki_host.target;
	ap_ssid = chiaki_host.ap_ssid;
	ap_bssid = chiaki_host.ap_bssid;
	ap_key = chiaki_host.ap_key;
	ap_name = chiaki_host.ap_name;
	server_nickname = chiaki_host.server_nickname;
	memcpy(rp_regist_key, chiaki_host.rp_regist_key, sizeof(rp_regist_key));
	rp_key_type = chiaki_host.rp_key_type;
	memcpy(rp_key, chiaki_host.rp_key, sizeof(rp_key));
	console_pin = QString::number(chiaki_host.console_pin);
}

void RegisteredHost::SetConsolePin(RegisteredHost &host, QString console_pin)
{
	host.console_pin = console_pin.toUtf8().constData();
}

QJsonObject RegisteredHost::ToJson() const
{
    return {
        {"target", static_cast<int>(target)},
        {"ap_ssid", ap_ssid},
        {"ap_bssid", ap_bssid},
        {"ap_key", ap_key},
        {"ap_name", ap_name},
        {"server_nickname", server_nickname},
        {"server_mac", server_mac.ToString()},
        {"rp_regist_key", QString::fromLatin1(
            GetRPRegistKey().toBase64())},
        {"rp_key_type", static_cast<qint64>(rp_key_type)},
        {"rp_key", QString::fromLatin1(
            GetRPKey().toBase64())},
        {"console_pin", console_pin}
    };
}

bool RegisteredHost::FromJson(
    const QJsonObject &object, RegisteredHost &host)
{
    const int target = object.value("target").toInt(-1);

    switch(target)
    {
        case CHIAKI_TARGET_PS4_8:
        case CHIAKI_TARGET_PS4_9:
        case CHIAKI_TARGET_PS4_10:
        case CHIAKI_TARGET_PS5_1:
            break;

        default:
            return false;
    }

    for(const char *field : {
        "ap_ssid", "ap_bssid", "ap_key", "ap_name",
        "server_nickname", "server_mac", "rp_regist_key",
        "rp_key", "console_pin"
    })
    {
        if(!object.value(QLatin1String(field)).isString())
            return false;
    }

    const QByteArray mac_text =
        object.value("server_mac").toString().toLatin1();

    const QByteArray mac = QByteArray::fromHex(mac_text);

    if(mac.size() != 6 || mac.toHex() != mac_text ||
       mac == QByteArray(6, char(0)))
        return false;

    const QByteArray regist_text =
        object.value("rp_regist_key").toString().toLatin1();

    const QByteArray regist_key =
        QByteArray::fromBase64(regist_text);

    const QByteArray key_text =
        object.value("rp_key").toString().toLatin1();

    const QByteArray key = QByteArray::fromBase64(key_text);

    if(regist_key.size() != sizeof(host.rp_regist_key) ||
       key.size() != sizeof(host.rp_key) ||
       regist_key.toBase64() != regist_text ||
       key.toBase64() != key_text)
        return false;

    const qint64 key_type =
        object.value("rp_key_type").toInteger(-1);

    if(key_type < 0 || key_type > 0xffffffffLL)
        return false;

    RegisteredHost result;

    result.target = static_cast<ChiakiTarget>(target);
    result.ap_ssid = object.value("ap_ssid").toString();
    result.ap_bssid = object.value("ap_bssid").toString();
    result.ap_key = object.value("ap_key").toString();
    result.ap_name = object.value("ap_name").toString();
    result.server_nickname =
        object.value("server_nickname").toString();

    result.server_mac = HostMAC(
        reinterpret_cast<const uint8_t *>(mac.constData()));

    memcpy(result.rp_regist_key, regist_key.constData(),
           sizeof(result.rp_regist_key));

    memcpy(result.rp_key, key.constData(),
           sizeof(result.rp_key));

    result.rp_key_type = static_cast<uint32_t>(key_type);
    result.console_pin = object.value("console_pin").toString();

    host = result;

    return true;
}

void HiddenHost::SaveToSettings(QSettings *settings) const
{
	settings->setValue("server_nickname", server_nickname);
	settings->setValue("server_mac", QByteArray((const char *)server_mac.GetMAC(), 6));
}

HiddenHost HiddenHost::LoadFromSettings(QSettings *settings)
{
	HiddenHost r;
	r.server_nickname = settings->value("server_nickname").toString();
	auto server_mac = settings->value("server_mac").toByteArray();
	if(server_mac.size() == 6)
		r.server_mac = HostMAC((const uint8_t *)server_mac.constData());
	return r;
}

ManualHost::ManualHost()
{
	id = -1;
	registered = false;
}

ManualHost::ManualHost(int id, const QString &host, bool registered, const HostMAC &registered_mac)
	: id(id),
	host(host),
	registered(registered),
	registered_mac(registered_mac)
{
}

ManualHost::ManualHost(int id, const ManualHost &o)
	: id(id),
	host(o.host),
	registered(o.registered),
	registered_mac(o.registered_mac)
{
}

void ManualHost::SetHost(const QString &hostadd)
{
	host = hostadd;
}


void ManualHost::SaveToSettings(QSettings *settings) const
{
	settings->setValue("id", id);
	settings->setValue("host", host);
	settings->setValue("registered", registered);
	settings->setValue("registered_mac", QByteArray((const char *)registered_mac.GetMAC(), 6));
}

ManualHost ManualHost::LoadFromSettings(QSettings *settings)
{
	ManualHost r;
	r.id = settings->value("id", -1).toInt();
	r.host = settings->value("host").toString();
	r.registered = settings->value("registered").toBool();
	auto registered_mac = settings->value("registered_mac").toByteArray();
	if(registered_mac.size() == 6)
		r.registered_mac = HostMAC((const uint8_t *)registered_mac.constData());
	return r;
}

PsnHost::PsnHost()
{
	duid = QString();
	name = QString();
	ps5 = false;
}

PsnHost::PsnHost(const QString &duid, const QString &name, bool ps5)
	: duid(duid),
	name(name),
	ps5(ps5)
{
}

ChiakiTarget PsnHost::GetTarget() const
{
	if(ps5)
	{
		ChiakiTarget target = CHIAKI_TARGET_PS5_1;
		return target;
	}
	else
	{
		ChiakiTarget target = CHIAKI_TARGET_PS4_10;
		return target;
	}
}
