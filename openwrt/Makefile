include $(TOPDIR)/rules.mk

PKG_NAME:=sysu-authd
PKG_VERSION:=2.0
PKG_RELEASE:=2

PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)-$(PKG_VERSION)

include $(INCLUDE_DIR)/package.mk

define Package/sysu-authd
  SECTION:=net
  CATEGORY:=Network
  TITLE:=SYSU campus network authentication with LuCI
  DEPENDS:=+libc +uci +ubus +netifd +jsonfilter +rpcd +jshn +coreutils-timeout +flock +luci-base
  CONFLICTS:=luci-app-sysu-authd
endef

define Package/sysu-authd/description
  SYSU campus network 802.1X/Ruijie-compatible authentication daemon
  with LuCI status, credential management, and settings.
endef

define Build/Prepare
	$(CP) ./source/Makefile ./source/src $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(MAKE) -C $(PKG_BUILD_DIR) \
		CC="$(TARGET_CC)" \
		AR="$(TARGET_AR)" \
		CFLAGS="$(TARGET_CFLAGS)" \
		LDFLAGS="$(TARGET_LDFLAGS) -static-libgcc"
endef

define Package/sysu-authd/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/sysu-authd $(1)/usr/sbin/sysu-authd
	$(INSTALL_DIR) $(1)/etc/config
	$(INSTALL_CONF) ./files/etc/config/sysu-authd $(1)/etc/config/sysu-authd
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) ./files/etc/init.d/sysu-authd $(1)/etc/init.d/sysu-authd
	$(INSTALL_DIR) $(1)/usr/libexec/rpcd
	$(INSTALL_BIN) ./files/usr/libexec/rpcd/sysu-authd $(1)/usr/libexec/rpcd/sysu-authd
	$(INSTALL_DIR) -m 0700 $(1)/etc/sysu-authd
	$(INSTALL_DIR) $(1)/www
	$(CP) ./luci-app-sysu-authd/htdocs/. $(1)/www/
	$(CP) ./luci-app-sysu-authd/root/. $(1)/
endef

define Package/sysu-authd/conffiles
/etc/config/sysu-authd
endef

define Package/sysu-authd/postinst
#!/bin/sh
[ -n "$${IPKG_INSTROOT}" ] || {
	rm -f /tmp/luci-indexcache /tmp/luci-indexcache.*
	rm -rf /tmp/luci-modulecache/
	killall -HUP rpcd 2>/dev/null || true
}
exit 0
endef

$(eval $(call BuildPackage,sysu-authd))

# Older IPK SDKs generate CONTROL without a Replaces field.
Package/sysu-authd/CONTROL += $(newline)Replaces: luci-app-sysu-authd
