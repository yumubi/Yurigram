/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mcp/mcp_settings_ui.h"

#include "core/application.h"
#include "lang/lang_keys.h"
#include "mcp/mcp_core_args.h"
#include "mcp/mcp_core_text.h"
#include "mcp/mcp_server.h"
#include "mcp/mcp_settings.h"
#include "settings/settings_common.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_entity.h"
#include "ui/text/text_utilities.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

namespace Mcp {
namespace {

[[nodiscard]] QString StateText(ServerState state, int port) {
	switch (state) {
	case ServerState::Off:
		return tr::lng_settings_mcp_state_off(tr::now);
	case ServerState::Running:
		return tr::lng_settings_mcp_state_running(
			tr::now,
			lt_address,
			u"http://127.0.0.1:%1/mcp"_q.arg(port));
	case ServerState::PortBusy:
		return tr::lng_settings_mcp_state_port_busy(
			tr::now,
			lt_port,
			QString::number(port));
	}
	Unexpected("State in Mcp::StateText.");
}

void ShowPortBox(
		not_null<Window::SessionController*> controller,
		int current,
		Fn<void(int)> done) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(tr::lng_settings_mcp_port());
		const auto field = box->addRow(object_ptr<Ui::InputField>(
			box,
			st::defaultInputField,
			tr::lng_settings_mcp_port(),
			QString::number(current)));
		box->setFocusCallback([=] {
			field->setFocusFast();
		});
		const auto submit = [=] {
			const auto port = ParsePort(field->getLastText());
			if (!port) {
				field->showError();
				controller->showToast(
					tr::lng_settings_mcp_port_invalid(tr::now));
				return;
			}
			box->closeBox();
			done(*port);
		};
		field->submits() | rpl::on_next(submit, field->lifetime());
		box->addButton(tr::lng_settings_save(), submit);
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	}));
}

} // namespace

void SetupSettings(
		not_null<Ui::VerticalLayout*> container,
		not_null<Window::SessionController*> controller) {
	const auto server = &Core::App().mcpServer();
	const auto state = container->lifetime().make_state<
		rpl::variable<Settings>>(ReadSettings());
	const auto save = [=](Settings value) {
		if (value.enabled && value.token.isEmpty()) {
			value.token = GenerateToken();
		}
		WriteSettings(value);
		*state = value;
		server->apply();
	};
	const auto copy = [=](const QString &text, const QString &toast) {
		TextUtilities::SetClipboardText({ text });
		controller->showToast(toast);
	};

	const auto toggle = ::Settings::AddButtonWithIcon(
		container,
		tr::lng_settings_mcp_enable(),
		st::settingsButtonNoIcon);
	toggle->toggleOn(state->value(
	) | rpl::map([](const Settings &value) {
		return value.enabled;
	}));
	toggle->toggledChanges(
	) | rpl::filter([=](bool enabled) {
		return (enabled != state->current().enabled);
	}) | rpl::on_next([=](bool enabled) {
		auto value = state->current();
		value.enabled = enabled;
		save(value);
	}, toggle->lifetime());

	const auto wrap = container->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			container,
			object_ptr<Ui::VerticalLayout>(container)));
	const auto inner = wrap->entity();
	wrap->toggleOn(state->value(
	) | rpl::map([](const Settings &value) {
		return value.enabled;
	}));
	wrap->finishAnimating();

	const auto status = ::Settings::AddButtonWithLabel(
		inner,
		tr::lng_settings_mcp_status(),
		rpl::combine(
			server->stateValue(),
			state->value()
		) | rpl::map([](ServerState serverState, const Settings &value) {
			return StateText(serverState, value.port);
		}),
		st::settingsButtonNoIcon);
	status->addClickHandler([=] {
		server->apply();
	});

	::Settings::AddButtonWithLabel(
		inner,
		tr::lng_settings_mcp_port(),
		state->value() | rpl::map([](const Settings &value) {
			return QString::number(value.port);
		}),
		st::settingsButtonNoIcon
	)->addClickHandler([=] {
		ShowPortBox(controller, state->current().port, [=](int port) {
			auto value = state->current();
			value.port = port;
			save(value);
		});
	});

	::Settings::AddButtonWithIcon(
		inner,
		tr::lng_settings_mcp_copy_command(),
		st::settingsButtonNoIcon
	)->addClickHandler([=] {
		const auto &value = state->current();
		copy(
			ClaudeAddCommand(value.port, value.token),
			tr::lng_settings_mcp_command_copied(tr::now));
	});

	::Settings::AddButtonWithLabel(
		inner,
		tr::lng_settings_mcp_copy_token(),
		state->value() | rpl::map([](const Settings &value) {
			return MaskToken(value.token);
		}),
		st::settingsButtonNoIcon
	)->addClickHandler([=] {
		copy(
			QString::fromLatin1(state->current().token),
			tr::lng_settings_mcp_token_copied(tr::now));
	});

	::Settings::AddButtonWithIcon(
		inner,
		tr::lng_settings_mcp_regenerate_token(),
		st::settingsButtonNoIcon
	)->addClickHandler([=] {
		controller->show(Ui::MakeConfirmBox({
			.text = tr::lng_settings_mcp_regenerate_confirm(),
			.confirmed = [=](Fn<void()> close) {
				auto value = state->current();
				value.token = GenerateToken();
				save(value);
				close();
				controller->showToast(
					tr::lng_settings_mcp_regenerated(tr::now));
			},
		}));
	});

	Ui::AddSkip(container);
	Ui::AddDividerText(container, tr::lng_settings_mcp_about());
}

} // namespace Mcp
