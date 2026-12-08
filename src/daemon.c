#define _POSIX_C_SOURCE 200809L

#include "daemon.h"

#include "eap.h"
#include "log.h"
#include "status.h"
#include "utils.h"

#include <string.h>
#include <time.h>

int daemon_init(daemon_ctx_t *ctx, const config_t *cfg,
		const profile_t *profile, bool dry_run)
{
	state_machine_deps_t deps;
	char identity[SYSU_AUTHD_MAX_STR];

	if (ctx == NULL || cfg == NULL || profile == NULL)
		return -1;

	memset(ctx, 0, sizeof(*ctx));
	ctx->config = *cfg;
	ctx->profile = *profile;
	ctx->dry_run = dry_run;

	if (!ctx->config.enabled) {
		LOG_WARN("sysu-authd is disabled by config");
		return 0;
	}

	if (auth_backend_create(ctx->config.auth_backend, &ctx->backend) != 0) {
		LOG_ERROR("unknown auth backend: %s", ctx->config.auth_backend);
		return -1;
	}

	if (dry_run) {
		if (ctx->config.username[0] == '\0')
			(void)safe_strcpy(ctx->config.username, sizeof(ctx->config.username), "dry-run");
		(void)safe_strcpy(ctx->password, sizeof(ctx->password), "dry-run-password");
	} else if (config_read_credentials(&ctx->config, ctx->password,
					   sizeof(ctx->password)) != 0) {
		auth_backend_destroy(&ctx->backend);
		return -1;
	}

	if (eap_format_identity(identity, sizeof(identity), ctx->config.identity_format,
				ctx->config.username) != 0) {
		LOG_ERROR("identity_format is invalid or expands beyond %zu bytes",
			  sizeof(identity) - 1U);
		auth_backend_destroy(&ctx->backend);
		clear_bytes(ctx->password, sizeof(ctx->password));
		return -1;
	}

	memset(&deps, 0, sizeof(deps));
	deps.config = &ctx->config;
	deps.profile = &ctx->profile;
	deps.backend = &ctx->backend;
	deps.password = ctx->password;
	deps.dry_run = dry_run;

	state_machine_init(&ctx->sm, &deps);

	return 0;
}

static void publish_status(const daemon_ctx_t *ctx)
{
	status_snapshot_t snapshot;

	status_collect(&snapshot, ctx);
	status_log_debug(&snapshot);
	if (!ctx->dry_run && status_write_json(&snapshot, SYSU_AUTHD_STATUS_FILE) != 0)
		LOG_DEBUG("failed to write status file: %s", SYSU_AUTHD_STATUS_FILE);
}

int daemon_run(daemon_ctx_t *ctx, const volatile sig_atomic_t *stop_requested)
{
	uint64_t last_status_ms = 0;
	auth_state_t last_state = STATE_INIT;
	bool published = false;
	int result = 0;
	struct timespec tick;

	if (ctx == NULL || stop_requested == NULL)
		return -1;

	if (!ctx->config.enabled)
		return 0;

	LOG_INFO("sysu-authd starting: interface=%s device=%s profile=%s backend=%s",
		 ctx->config.interface,
		 ctx->config.device[0] != '\0' ? ctx->config.device : "(auto)",
		 ctx->profile.profile_name,
		 ctx->backend.name);

	if (state_machine_dispatch(&ctx->sm, SM_EVENT_START) != 0)
		return -1;

	tick.tv_sec = (time_t)(ctx->config.tick_interval_msec / 1000U);
	tick.tv_nsec = (long)(ctx->config.tick_interval_msec % 1000U) * 1000000L;
	while (!*stop_requested && !state_machine_is_stopped(&ctx->sm)) {
		uint64_t now = now_msec();

		if (state_machine_tick(&ctx->sm, now) != 0) {
			result = -1;
			break;
		}

		if (!published || ctx->sm.state != last_state || now - last_status_ms >= 5000U) {
			publish_status(ctx);
			published = true;
			last_status_ms = now;
			last_state = ctx->sm.state;
		}

		if (ctx->dry_run && ctx->sm.state == STATE_ONLINE)
			break;
		if (ctx->dry_run && ctx->sm.state == STATE_FAILED) {
			result = -1;
			break;
		}
		if (!*stop_requested)
			(void)nanosleep(&tick, NULL);
	}

	if (ctx->dry_run && ctx->sm.state != STATE_ONLINE)
		result = -1;
	state_machine_stop(&ctx->sm);
	publish_status(ctx);
	LOG_INFO("sysu-authd stopped");
	return result;
}

void daemon_cleanup(daemon_ctx_t *ctx)
{
	if (ctx == NULL)
		return;

	if (ctx->config.enabled)
		state_machine_cleanup(&ctx->sm);
	auth_backend_destroy(&ctx->backend);
	clear_bytes(ctx->password, sizeof(ctx->password));
}
