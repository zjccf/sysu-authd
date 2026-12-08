'use strict';
'require view';
'require rpc';
'require poll';

function declare(method, params) {
	return rpc.declare({
		object: 'sysu-authd',
		method: method,
		params: params,
		reject: true,
		expect: { '': {} }
	});
}

var callStatus = declare('status');
var callCredentials = declare('credentials');
var saveCredentials = declare('save_credentials', [ 'username', 'password' ]);
var actions = { start: declare('start'), reconnect: declare('reconnect'), stop: declare('stop') };

function readCredentials() {
	return callCredentials().then(function(result) {
		if (typeof result.configured !== 'boolean' || typeof result.username !== 'string')
			throw new Error();

		return result;
	}).catch(function() {
		return { error: _('Could not read the campus account settings.') };
	});
}

function readStatus() {
	return callStatus().then(function(data) {
		if (!data || typeof data.state !== 'string' || !data.state)
			throw new Error(_('The service returned no state.'));

		return { data: data };
	}).catch(function(error) {
		return { error: error.message || _('Could not read the service status.') };
	});
}

function describe(status, configured) {
	switch (status.state) {
	case 'ONLINE':
		return [ _('Online'), _('Campus network authentication is active.'), 'online' ];
	case 'INIT':
	case 'LOAD_CONFIG':
	case 'STARTING':
		return [ _('Starting'), _('The service is loading its configuration.'), 'working' ];
	case 'WAIT_LINK':
		return [ _('Waiting for link'), _('Check the WAN cable and the selected network device.'), 'working' ];
	case 'PREPARE_INTERFACE':
	case 'AUTHENTICATING':
		return [ _('Authenticating'), _('Waiting for the campus network to accept the credentials.'), 'working' ];
	case 'AUTH_SUCCESS':
	case 'DHCP_RENEWING':
		return [ _('Waiting for DHCP'), _('Authentication succeeded. Waiting for an IPv4 address and default route.'), 'working' ];
	case 'AUTH_FAILED':
	case 'RECOVERING':
		return [ _('Reconnecting'), _('The service will retry automatically.'), 'warning' ];
	case 'FAILED':
		return [ _('Connection failed'), _('Check the reported error, then select Reconnect.'), 'error' ];
	case 'STOPPED':
		if (configured === false)
			return [ _('Setup required'), _('Set up a campus account to start authentication.'), 'idle' ];

		if (status.enabled === false)
			return [ _('Service disabled'), _('Enable the service in Settings to connect.'), 'idle' ];

		return [ _('Service stopped'), _('Select Start to connect to the campus network.'), 'idle' ];
	default:
		return [ _('Status unavailable'), _('The service state could not be determined.'), 'idle' ];
	}
}

function displayValue(value) {
	return value == null || value === '' ? '—' : String(value);
}

function lastSuccess(value) {
	var date = new Date(Number(value) * 1000);

	return Number(value) > 0 && !isNaN(date.getTime())
		? date.toLocaleString()
		: _('Never');
}

return view.extend({
	load: function() {
		return Promise.all([ readStatus(), readCredentials() ]);
	},

	render: function(initial) {
		var pending = false;
		var revision = 0;
		var current = {};
		var credentials = initial[1];
		var editing = false;
		var fields = {};
		var buttons = {};
		var accountTitle = E('h3', { 'id': 'sysu-account-title' });
		var accountDescription = E('p');
		var accountFeedback = E('p', { 'class': 'sysu-status__account-feedback', 'role': 'status' });
		var username = E('input', {
			'id': 'sysu-netid',
			'name': 'username',
			'type': 'text',
			'autocomplete': 'username',
			'autocapitalize': 'none',
			'spellcheck': 'false',
			'required': '',
			'pattern': '[^\\x00-\\x20]+'
		});
		var password = E('input', {
			'id': 'sysu-campus-password',
			'name': 'password',
			'type': 'password',
			'autocomplete': 'new-password',
			'required': ''
		});
		var saveAccount = E('button', { 'type': 'submit', 'class': 'sysu-status__button sysu-status__button--primary' },
			_('Save and connect'));
		var cancelAccount = E('button', { 'type': 'button', 'class': 'sysu-status__button', 'click': function() {
			editing = false;
			password.value = '';
			showCredentials();
			editAccount.focus();
		} }, _('Cancel'));
		var editAccount = E('button', { 'type': 'button', 'class': 'sysu-status__button', 'click': function() {
			if (pending || !L.hasViewPermission())
				return;

			editing = true;
			setText(accountFeedback, '');
			showCredentials();
			username.focus();
		} }, _('Edit account'));
		var retryAccount = E('button', { 'type': 'button', 'class': 'sysu-status__button', 'click': function() {
			if (pending)
				return;

			pending = true;
			updateButtons();
			return readCredentials().then(function(result) {
				credentials = result;
				return readStatus().then(show);
			}).finally(function() {
				pending = false;
				showCredentials();
			});
		} }, _('Retry'));
		var accountForm = E('form', { 'method': 'post', 'class': 'sysu-status__account-form', 'submit': submitAccount }, [
			E('div', { 'class': 'sysu-status__account-field' }, [
				E('label', { 'for': 'sysu-netid' }, _('NetID')),
				username
			]),
			E('div', { 'class': 'sysu-status__account-field' }, [
				E('label', { 'for': 'sysu-campus-password' }, _('Campus network password')),
				password
			]),
			E('div', { 'class': 'sysu-status__account-actions' }, [ saveAccount, cancelAccount ])
		]);
		var account = E('section', { 'id': 'sysu-account', 'class': 'sysu-status__account', 'aria-labelledby': 'sysu-account-title' }, [
			E('div', { 'class': 'sysu-status__account-header' }, [
				E('div', [ accountTitle, accountDescription ]),
				editAccount,
				retryAccount
			]),
			accountForm,
			accountFeedback
		]);
		var heading = E('span');
		var description = E('p', { 'class': 'sysu-status__description' });
		var feedback = E('p', { 'class': 'sysu-status__feedback', 'role': 'status' });
		var freshness = E('span', { 'class': 'sysu-status__freshness' });
		var issueLabel = E('strong');
		var issueText = E('p');
		var issue = E('div', { 'class': 'sysu-status__issue', 'role': 'status', 'hidden': '' }, [
			issueLabel,
			issueText
		]);
		var hero = E('section', { 'class': 'sysu-status__hero', 'aria-label': _('Connection status') }, [
			E('div', { 'class': 'sysu-status__summary', 'aria-live': 'polite', 'aria-atomic': 'true' }, [
				E('h3', [ E('span', { 'class': 'sysu-status__indicator', 'aria-hidden': 'true' }), heading ]),
				description
			]),
			E('div', { 'class': 'sysu-status__actions', 'role': 'group', 'aria-label': _('Service controls') }, [
				actionButton('start', _('Start')),
				actionButton('reconnect', _('Reconnect')),
				actionButton('stop', _('Stop'))
			])
		]);
		var root = E('div', { 'class': 'sysu-status' }, [
			E('link', { 'rel': 'stylesheet', 'href': L.resource('view/network/sysu-authd/status.css') }),
			E('div', { 'class': 'sysu-status__header' }, [
				E('h2', _('SYSU Auth')),
				E('a', { 'class': 'sysu-status__settings', 'href': L.url('admin/network/sysu-authd/config') },
					_('Settings'))
			]),
				account,
				hero,
			feedback,
			issue,
			E('dl', { 'class': 'sysu-status__metrics' }, [
				field('link', _('WAN link')),
				field('wan_ip', _('WAN IPv4'), true),
				field('last_success', _('Last authentication'))
			]),
			E('div', { 'class': 'sysu-status__panels' }, [
				panel(_('Network details'), [
					field('interface', _('Interface'), true),
					field('device', _('Device'), true),
					field('gateway', _('Gateway'), true),
					field('dns', _('DNS'), true)
				]),
				panel(_('Authentication details'), [
					field('profile', _('Profile'), true),
					field('backend', _('Backend'), true),
					field('retry_count', _('Retries')),
					field('enabled', _('Service setting'))
				])
			]),
			freshness
		]);

		function field(key, label, technical) {
			fields[key] = E('dd', { 'class': technical ? 'sysu-status__value--technical' : null });

			return E('div', { 'class': 'sysu-status__field' }, [ E('dt', label), fields[key] ]);
		}

		function panel(title, items) {
			return E('section', { 'class': 'sysu-status__panel' }, [
				E('h3', title),
				E('dl', items)
			]);
		}

		function actionButton(action, label) {
			buttons[action] = E('button', {
				'type': 'button',
				'class': 'sysu-status__button',
				'click': function() { return run(action); }
			}, label);

			return buttons[action];
		}

		function setText(node, value) {
			if (node.textContent !== value)
				node.textContent = value;
		}

		function updateButtons() {
			var unavailable = !L.hasViewPermission() || pending;
			var stopped = current.state === 'STOPPED';
			var running = current.state && current.state !== 'UNKNOWN' && !stopped;

			buttons.start.disabled = unavailable || credentials.configured === false || current.enabled === false || !!running;
			buttons.reconnect.disabled = unavailable || credentials.configured === false || current.enabled === false || stopped;
			buttons.stop.disabled = unavailable || stopped;
			buttons.start.classList.toggle('sysu-status__button--primary', stopped);
			buttons.reconnect.classList.toggle('sysu-status__button--primary', !stopped);
			saveAccount.disabled = unavailable;
			cancelAccount.disabled = unavailable;
			editAccount.disabled = unavailable;
			retryAccount.disabled = pending;
			username.readOnly = unavailable;
			password.readOnly = unavailable;
		}

		function showCredentials() {
			var canEdit = !!L.hasViewPermission();
			var configured = credentials.configured === true;
			var heading = configured ? _('Campus account') : _('Connect to the campus network');
			var description = credentials.error || _('Enter your campus NetID and password.');

			if (configured) {
				description = credentials.username;
				username.value = credentials.username;
			} else if (!canEdit && !credentials.error) {
				description = _('Ask a router administrator to set up the campus account.');
			} else if (!credentials.error) {
				username.value = credentials.username;
			}

			setText(accountTitle, heading);
			setText(accountDescription, description);
			accountForm.hidden = !canEdit || !!credentials.error || (configured && !editing);
			editAccount.hidden = !canEdit || !configured || editing;
			cancelAccount.hidden = !configured;
			retryAccount.hidden = !credentials.error;
			account.classList.toggle('sysu-status__account--compact', accountForm.hidden);
			updateButtons();
		}

		function submitAccount(event) {
			event.preventDefault();
			if (pending || !L.hasViewPermission() || accountForm.hidden)
				return;

			if (/[\x00\r\n]/.test(password.value)) {
				setText(accountFeedback, _('The password must fit on one line.'));
				password.focus();
				return;
			}

			pending = true;
			revision++;
			updateButtons();
			accountForm.setAttribute('aria-busy', 'true');
			setText(accountFeedback, _('Saving the campus account and requesting a connection…'));

			return saveCredentials(username.value, password.value).then(function(result) {
				if (result.saved === true || result.ok === true) {
					password.value = '';
					credentials = { configured: true, username: username.value };
					editing = false;
					showCredentials();
					setText(accountFeedback, result.ok === true ?
						_('Credentials saved. Follow the connection status below.') :
						(result.message || _('Credentials saved. The service could not start.')));
					return readStatus().then(show);
				}

				setText(accountFeedback, result.message || _('Could not save the campus account.'));
			}).catch(function() {
				setText(accountFeedback, _('Could not confirm whether the campus account was saved.'));
			}).finally(function() {
				pending = false;
				accountForm.removeAttribute('aria-busy');
				updateButtons();
				if (accountForm.hidden && !editAccount.hidden && document.documentElement.contains(root))
					editAccount.focus();
			});
		}

		function show(result) {
			var status, details, hasLink;

			if (result.data)
				current = result.data;

			status = current;
			details = describe(status, credentials.configured);
			hasLink = ['STARTING', 'STOPPED', 'UNKNOWN'].indexOf(status.state) === -1 &&
				typeof status.link_status === 'boolean';

			hero.setAttribute('data-tone', details[2]);
			setText(heading, details[0]);
			setText(description, details[1]);

			setText(fields.link, hasLink ? (status.link_status ? _('Up') : _('Down')) : '—');
			setText(fields.last_success, status.last_success_time == null ? '—' : lastSuccess(status.last_success_time));
			setText(fields.enabled, typeof status.enabled === 'boolean'
				? (status.enabled ? _('Enabled') : _('Disabled')) : '—');

			[ 'wan_ip', 'interface', 'device', 'gateway', 'dns', 'profile', 'backend', 'retry_count' ].forEach(function(key) {
				setText(fields[key], displayValue(status[key]));
			});

			setText(freshness, result.error ? '' : _('Updates every 5 seconds'));
			setText(issueLabel, !result.error ? _('Last reported error')
				: (status.state ? _('Status refresh failed. Showing last known values.') : _('Status refresh failed')));
			setText(issueText, result.error || status.last_error || '');
			issue.hidden = !result.error && (!status.last_error || status.state === 'STARTING');

			updateButtons();
		}

		function run(action) {
			if (pending || !L.hasViewPermission() || buttons[action].disabled)
				return Promise.resolve();

			pending = true;
			revision++;
			updateButtons();
			setText(feedback, _('Sending service request…'));

			return actions[action]().then(function(result) {
				if (result.ok !== true)
					throw new Error(result.message || _('Command failed with code %d').format(result.code || 1));

				setText(feedback, _('Service request accepted.'));
				return readStatus().then(show);
			}).catch(function(error) {
				setText(feedback, error.message || _('The service request failed.'));
			}).finally(function() {
				pending = false;
				updateButtons();
			});
		}

		function refresh() {
			var requestedRevision = revision;

			if (!document.documentElement.contains(root)) {
				poll.remove(refresh);
				return;
			}
			if (pending)
				return;

			return readStatus().then(function(result) {
				if (!pending && requestedRevision === revision && document.documentElement.contains(root))
					show(result);
			});
		}

		showCredentials();
		show(initial[0]);
		window.setTimeout(function() {
			if (document.documentElement.contains(root))
				poll.add(refresh, 5);
		}, 0);

		return root;
	},

	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
