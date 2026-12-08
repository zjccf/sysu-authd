'use strict';
'require view';
'require form';

function flagDefault(option, value) {
	option.default = value ? option.enabled : option.disabled;
	option.rmempty = false;
	return option;
}

function numberOption(section, tab, name, title, defaultValue, max) {
	var option = section.taboption(tab, form.Value, name, title);

	option.datatype = 'and(uinteger,range(1,%d))'.format(max);
	option.default = defaultValue;
	option.rmempty = false;

	return option;
}

return view.extend({
	render: function() {
		var m, s, o, initial;

		m = new form.Map('sysu-authd', _('SYSU Auth'));
		s = m.section(form.NamedSection, 'main', 'sysu-authd');
		s.addremove = false;
		s.tab('connection', _('Connection'));
		s.tab('authentication', _('Authentication'));
		s.tab('recovery', _('Recovery'));
		s.tab('advanced', _('Advanced'));

		flagDefault(s.taboption('connection', form.Flag, 'enabled', _('Enable automatic authentication')), false);

		o = s.taboption('connection', form.Value, 'interface', _('OpenWrt interface'));
		o.default = 'wan';
		o.rmempty = false;

		o = s.taboption('connection', form.Value, 'device', _('Ethernet device'),
			_('Leave empty to use the device associated with the OpenWrt interface.'));
		o.placeholder = _('Automatic');
		o.rmempty = true;

		o = s.taboption('authentication', form.ListValue, 'profile', _('Authentication profile'));
		o.value('sysu_ruijie', _('SYSU Ruijie'));
		o.value('standard', _('Standard 802.1X'));
		o.default = 'sysu_ruijie';
		o.rmempty = false;

		o = s.taboption('authentication', form.ListValue, 'auth_backend', _('Authentication backend'));
		o.value('', _('Use profile default'));
		o.value('ruijie_compat', _('Ruijie compatibility'));
		o.value('standard_eapol', _('Standard EAPOL'));
		o.rmempty = true;

		o = s.taboption('authentication', form.Value, 'identity_format', _('Identity format'),
			_('The plugin replaces %u with your NetID.'));
		o.default = '%u';
		o.rmempty = false;

		o = s.taboption('authentication', form.ListValue, 'eapol_version', _('EAPOL version'));
		o.value('0', _('Use profile default'));
		o.value('1', '1');
		o.value('2', '2');
		o.value('3', '3');
		o.default = '0';
		o.rmempty = false;

		flagDefault(s.taboption('authentication', form.Flag, 'reauth_enable', _('Respond to reauthentication requests')), true);
		flagDefault(s.taboption('authentication', form.Flag, 'logoff_on_stop', _('Log off when the service stops')), true);
		numberOption(s, 'authentication', 'auth_timeout_sec', _('Authentication timeout (seconds)'), '30', 3600);

		flagDefault(s.taboption('recovery', form.Flag, 'dhcp_after_success', _('Renew DHCP after successful authentication')), true);
		numberOption(s, 'recovery', 'dhcp_timeout_sec', _('DHCP timeout (seconds)'), '30', 3600);
		flagDefault(s.taboption('recovery', form.Flag, 'healthcheck_enable', _('Monitor the connection')), true);
		numberOption(s, 'recovery', 'online_check_interval_sec', _('Connection check interval (seconds)'), '10', 3600);
		flagDefault(s.taboption('recovery', form.Flag, 'retry_forever', _('Retry automatically'),
			_('When disabled, the service stops trying after a failed attempt.')), true);
		initial = numberOption(s, 'recovery', 'retry_initial', _('Initial retry delay (seconds)'), '3', 86400);
		o = numberOption(s, 'recovery', 'retry_max', _('Maximum retry delay (seconds)'), '300', 86400);
		o.validate = function(sectionId, value) {
			if (Number(value) < Number(initial.formvalue(sectionId)))
				return _('Maximum retry delay must be at least the initial delay.');

			return true;
		};

		o = s.taboption('advanced', form.ListValue, 'log_level', _('Log level'));
		o.value('error', _('Error'));
		o.value('warn', _('Warning'));
		o.value('info', _('Info'));
		o.value('debug', _('Debug'));
		o.default = 'info';
		o.rmempty = false;
		numberOption(s, 'advanced', 'tick_interval_msec', _('State check interval (milliseconds)'), '250', 1000);

		return m.render().then(function(settings) {
			return E('div', [
				E('p', [ E('a', { 'href': L.url('admin/network/sysu-authd/status') + '#sysu-account' },
					[ _('Set up or change the campus account') ]) ]),
				settings
			]);
		});
	}
});
