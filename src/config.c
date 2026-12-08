#define _POSIX_C_SOURCE 200809L

#include "config.h"

#include "log.h"
#include "utils.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int parse_positive(const char *value, unsigned int max, unsigned int *result)
{
	int parsed = parse_int(value, 0);

	if (parsed < 1 || (unsigned int)parsed > max)
		return -1;
	*result = (unsigned int)parsed;
	return 0;
}

static int parse_retry_policy(retry_policy_t *policy, const char *value)
{
	char tmp[SYSU_AUTHD_MAX_STR];
	char *part;
	char *saveptr = NULL;

	if (value == NULL || safe_strcpy(tmp, sizeof(tmp), value) != 0)
		return -1;

	part = strtok_r(tmp, ",", &saveptr);
	if (part == NULL)
		return -1;
	while (part != NULL) {
		char *eq;
		char *key;
		char *val;

		eq = strchr(part, ':');
		if (eq == NULL)
			eq = strchr(part, '=');
		if (eq == NULL)
			return -1;

		*eq = '\0';
		key = trim_ascii(part);
		val = trim_ascii(eq + 1);

		if (strcmp(key, "initial") == 0 || strcmp(key, "max") == 0) {
			unsigned int delay;

			if (parse_positive(val, 86400U, &delay) != 0)
				return -1;
			if (strcmp(key, "initial") == 0)
				policy->initial_delay_sec = (int)delay;
			else
				policy->max_delay_sec = (int)delay;
		} else if (strcmp(key, "forever") != 0 ||
			   parse_bool(val, &policy->forever) != 0) {
			return -1;
		}

		part = strtok_r(NULL, ",", &saveptr);
	}

	if (policy->max_delay_sec < policy->initial_delay_sec)
		return -1;

	return 0;
}

static int set_config_value(config_t *cfg, const char *key, const char *value)
{
	if (strcmp(key, "enabled") == 0) {
		return parse_bool(value, &cfg->enabled);
	} else if (strcmp(key, "interface") == 0) {
		return safe_strcpy(cfg->interface, sizeof(cfg->interface), value);
	} else if (strcmp(key, "device") == 0) {
		return safe_strcpy(cfg->device, sizeof(cfg->device), value);
	} else if (strcmp(key, "username") == 0) {
		return safe_strcpy(cfg->username, sizeof(cfg->username), value);
	} else if (strcmp(key, "password_file") == 0) {
		return safe_strcpy(cfg->password_file, sizeof(cfg->password_file), value);
	} else if (strcmp(key, "credentials_file") == 0) {
		return safe_strcpy(cfg->credentials_file, sizeof(cfg->credentials_file), value);
	} else if (strcmp(key, "profile") == 0) {
		return safe_strcpy(cfg->profile, sizeof(cfg->profile), value);
	} else if (strcmp(key, "auth_backend") == 0) {
		return safe_strcpy(cfg->auth_backend, sizeof(cfg->auth_backend), value);
	} else if (strcmp(key, "identity_format") == 0) {
		return safe_strcpy(cfg->identity_format, sizeof(cfg->identity_format), value);
	} else if (strcmp(key, "eapol_version") == 0) {
		if (*value == '\0' || strcmp(value, "0") == 0)
			cfg->eapol_version = 0;
		else
			return parse_positive(value, 3U, &cfg->eapol_version);
	} else if (strcmp(key, "dhcp_after_success") == 0) {
		return parse_bool(value, &cfg->dhcp_after_success);
	} else if (strcmp(key, "healthcheck_enable") == 0) {
		return parse_bool(value, &cfg->healthcheck_enable);
	} else if (strcmp(key, "logoff_on_stop") == 0) {
		return parse_bool(value, &cfg->logoff_on_stop);
	} else if (strcmp(key, "reauth_enable") == 0) {
		return parse_bool(value, &cfg->reauth_enable);
	} else if (strcmp(key, "retry_policy") == 0) {
		return parse_retry_policy(&cfg->retry_policy, value);
	} else if (strcmp(key, "log_level") == 0) {
		log_level_t invalid = (log_level_t)(LOG_LEVEL_DEBUG + 1);

		cfg->log_level = log_level_from_string(value, invalid);
		if (cfg->log_level == invalid)
			return -1;
	} else if (strcmp(key, "auth_timeout_sec") == 0) {
		return parse_positive(value, 3600U, &cfg->auth_timeout_sec);
	} else if (strcmp(key, "dhcp_timeout_sec") == 0) {
		return parse_positive(value, 3600U, &cfg->dhcp_timeout_sec);
	} else if (strcmp(key, "online_check_interval_sec") == 0) {
		return parse_positive(value, 3600U, &cfg->online_check_interval_sec);
	} else if (strcmp(key, "tick_interval_msec") == 0) {
		return parse_positive(value, 1000U, &cfg->tick_interval_msec);
	} else {
		LOG_WARN("unknown config key ignored: %s", key);
	}

	return 0;
}

void config_set_defaults(config_t *cfg)
{
	memset(cfg, 0, sizeof(*cfg));

	cfg->enabled = true;
	(void)safe_strcpy(cfg->interface, sizeof(cfg->interface), "wan");
	(void)safe_strcpy(cfg->password_file, sizeof(cfg->password_file),
			  "/etc/sysu-authd/password");
	(void)safe_strcpy(cfg->profile, sizeof(cfg->profile), "sysu_ruijie");
	cfg->dhcp_after_success = true;
	cfg->healthcheck_enable = true;
	cfg->logoff_on_stop = true;
	cfg->reauth_enable = true;
	cfg->retry_policy.initial_delay_sec = 3;
	cfg->retry_policy.max_delay_sec = 300;
	cfg->retry_policy.forever = true;
	cfg->log_level = LOG_LEVEL_INFO;
	cfg->auth_timeout_sec = 30;
	cfg->dhcp_timeout_sec = 30;
	cfg->online_check_interval_sec = 10;
	cfg->tick_interval_msec = 250;
}

static char *config_value(char *value)
{
	char *end;

	value = trim_ascii(value);
	if (*value == '"' || *value == '\'') {
		char quote = *value++;
		char *write = value;

		for (end = value; *end != '\0' && *end != quote; end++) {
			if (*end == '\\' && (end[1] == quote || end[1] == '\\'))
				end++;
			*write++ = *end;
		}
		if (*end != quote)
			return NULL;
		end = trim_ascii(end + 1);
		if (*end != '\0' && *end != '#')
			return NULL;
		*write = '\0';
		return value;
	}

	end = strchr(value, '#');
	if (end != NULL)
		*end = '\0';
	return trim_ascii(value);
}

int config_load_file(config_t *cfg, const char *path)
{
	FILE *fp;
	char line[513];
	unsigned int line_no = 0;
	int result = -1;
	int ch;

	if (path == NULL || *path == '\0')
		return 0;

	fp = fopen(path, "r");
	if (fp == NULL) {
		LOG_ERROR("failed to open config %s: %s", path, strerror(errno));
		return -1;
	}

	while ((ch = fgetc(fp)) != EOF) {
		size_t length = 0;
		char *p;
		char *eq;
		char *key;
		char *value;

		line_no++;
		for (; ch != EOF && ch != '\n'; ch = fgetc(fp)) {
			if (length == sizeof(line) - 1 || ch == '\0') {
				LOG_ERROR("invalid config line %u in %s", line_no, path);
				goto done;
			}
			line[length++] = (char)ch;
		}
		line[length] = '\0';
		p = trim_ascii(line);
		if (*p == '\0' || *p == '#')
			continue;

		eq = strchr(p, '=');
		if (eq == NULL) {
			LOG_ERROR("invalid config line %u in %s", line_no, path);
			goto done;
		}

		*eq = '\0';
		key = trim_ascii(p);
		value = config_value(eq + 1);

		if (*key == '\0' || value == NULL || set_config_value(cfg, key, value) != 0) {
			LOG_ERROR("invalid value for config key %s at %s:%u", key, path, line_no);
			goto done;
		}
	}

	if (feof(fp))
		result = 0;
	else
		LOG_ERROR("failed to read config %s: %s", path, strerror(errno));
done:
	fclose(fp);
	return result;
}

int config_validate(const config_t *cfg)
{
	const char *device = cfg->device;
	const char *iface = cfg->interface;

	if (*iface == '\0' || *iface == '-' ||
	    iface[strspn(iface, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-")] != '\0') {
		LOG_ERROR("invalid interface name");
		return -1;
	}
	if (strlen(device) >= IF_NAMESIZE || strcmp(device, ".") == 0 ||
	    strcmp(device, "..") == 0 || strpbrk(device, "/: \t\r\n\v\f") != NULL) {
		LOG_ERROR("invalid Linux device name");
		return -1;
	}
	return 0;
}

static FILE *open_credential_stream(int fd, const char *path, bool managed)
{
	FILE *fp;
	struct stat st;

	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
		LOG_ERROR("credential file %s must be a readable regular file", path);
		close(fd);
		return NULL;
	}
	if (managed && (st.st_uid != geteuid() || (st.st_mode & 0077) != 0)) {
		LOG_ERROR("credential file %s must be private and owned by the service user", path);
		close(fd);
		return NULL;
	}
	if (!managed && (st.st_mode & 0077) != 0)
		LOG_WARN("password file %s has group/other permissions; recommended mode is 0600", path);

	fp = fdopen(fd, "r");
	if (fp == NULL) {
		LOG_ERROR("failed to open credential file %s: %s", path, strerror(errno));
		close(fd);
	}
	return fp;
}

static bool read_credential_line(FILE *fp, char *buf, size_t buf_len)
{
	int ch;
	size_t len = 0;

	while ((ch = fgetc(fp)) != EOF && ch != '\n') {
		if (ch == '\0' || len == buf_len)
			return false;
		buf[len++] = (char)ch;
	}

	if (ch == '\n' && len > 0 && buf[len - 1] == '\r')
		len--;
	if (ferror(fp) || len >= buf_len || len == 0)
		return false;
	buf[len] = '\0';
	return true;
}

int config_read_credentials(config_t *cfg, char *password, size_t password_len)
{
	const char *path = cfg->credentials_file;
	bool managed = *path != '\0';
	bool valid;
	FILE *fp;
	int fd = -1;

	if (managed) {
		fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
		if (fd < 0 && errno == ENOENT)
			managed = false;
	}
	if (!managed) {
		path = cfg->password_file;
		if (*path == '\0') {
			LOG_ERROR("password_file is not configured");
			return -1;
		}
		if (cfg->username[0] == '\0') {
			LOG_ERROR("username is required");
			return -1;
		}
		fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
	}
	if (fd < 0) {
		LOG_ERROR("failed to open credential file %s: %s", path, strerror(errno));
		return -1;
	}

	fp = open_credential_stream(fd, path, managed);
	if (fp == NULL)
		return -1;

	valid = !managed || (read_credential_line(fp, cfg->username, sizeof(cfg->username)) &&
			     strpbrk(cfg->username, " \t\r\n\v\f") == NULL);
	valid = valid && read_credential_line(fp, password, password_len);
	if (managed)
		valid = valid && strpbrk(password, "\r\n") == NULL && fgetc(fp) == EOF && !ferror(fp);
	fclose(fp);

	if (!valid) {
		LOG_ERROR("invalid or unreadable credentials in %s", path);
		clear_bytes(password, password_len);
	}
	return valid ? 0 : -1;
}
