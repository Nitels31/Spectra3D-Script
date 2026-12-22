// SpecGram typed objects: parsed from yyjson values, raw JSON kept around.
#include "specgram.hpp"

namespace specgram {

namespace {

Json child(const Json& json, const char* key) { return json.get(key); }
std::string str_field(const Json& json, const char* key) { return child(json, key).as_string(); }
int64_t int_field(const Json& json, const char* key) { return child(json, key).as_int(0); }

template <typename T>
std::optional<T> opt_of(const Json& json, T (*parse)(const Json&)) {
    if (!json.valid()) return std::nullopt;
    return parse(json);
}

} // namespace

User User::from_json(const Json& json) {
    User u;
    u.id = int_field(json, "id");
    u.is_bot = child(json, "is_bot").as_bool(false);
    u.first_name = str_field(json, "first_name");
    u.last_name = str_field(json, "last_name");
    u.username = str_field(json, "username");
    u.language_code = str_field(json, "language_code");
    u.is_premium = child(json, "is_premium").as_bool(false);
    u.raw = json;
    return u;
}

Chat Chat::from_json(const Json& json) {
    Chat c;
    c.id = int_field(json, "id");
    c.type = str_field(json, "type");
    c.title = str_field(json, "title");
    c.username = str_field(json, "username");
    c.first_name = str_field(json, "first_name");
    c.last_name = str_field(json, "last_name");
    c.is_forum = child(json, "is_forum").as_bool(false);
    c.raw = json;
    return c;
}

MessageEntity MessageEntity::from_json(const Json& json) {
    MessageEntity e;
    e.type = str_field(json, "type");
    e.offset = (int)int_field(json, "offset");
    e.length = (int)int_field(json, "length");
    e.url = str_field(json, "url");
    e.language = str_field(json, "language");
    e.custom_emoji_id = str_field(json, "custom_emoji_id");
    e.raw = json;
    return e;
}

PhotoSize PhotoSize::from_json(const Json& json) {
    PhotoSize p;
    p.file_id = str_field(json, "file_id");
    p.file_unique_id = str_field(json, "file_unique_id");
    p.width = (int)int_field(json, "width");
    p.height = (int)int_field(json, "height");
    p.file_size = int_field(json, "file_size");
    p.raw = json;
    return p;
}

FileObject FileObject::from_json(const Json& json) {
    FileObject f;
    f.file_id = str_field(json, "file_id");
    f.file_unique_id = str_field(json, "file_unique_id");
    f.file_size = int_field(json, "file_size");
    f.file_path = str_field(json, "file_path");
    f.raw = json;
    return f;
}

Document Document::from_json(const Json& json) {
    Document d;
    d.file_id = str_field(json, "file_id");
    d.file_unique_id = str_field(json, "file_unique_id");
    d.file_name = str_field(json, "file_name");
    d.mime_type = str_field(json, "mime_type");
    d.file_size = int_field(json, "file_size");
    d.raw = json;
    return d;
}

Audio Audio::from_json(const Json& json) {
    Audio a;
    a.file_id = str_field(json, "file_id");
    a.file_unique_id = str_field(json, "file_unique_id");
    a.duration = (int)int_field(json, "duration");
    a.title = str_field(json, "title");
    a.performer = str_field(json, "performer");
    a.file_name = str_field(json, "file_name");
    a.mime_type = str_field(json, "mime_type");
    a.file_size = int_field(json, "file_size");
    a.raw = json;
    return a;
}

Video Video::from_json(const Json& json) {
    Video v;
    v.file_id = str_field(json, "file_id");
    v.file_unique_id = str_field(json, "file_unique_id");
    v.width = (int)int_field(json, "width");
    v.height = (int)int_field(json, "height");
    v.duration = (int)int_field(json, "duration");
    v.file_name = str_field(json, "file_name");
    v.mime_type = str_field(json, "mime_type");
    v.file_size = int_field(json, "file_size");
    v.raw = json;
    return v;
}

Voice Voice::from_json(const Json& json) {
    Voice v;
    v.file_id = str_field(json, "file_id");
    v.file_unique_id = str_field(json, "file_unique_id");
    v.duration = (int)int_field(json, "duration");
    v.mime_type = str_field(json, "mime_type");
    v.file_size = int_field(json, "file_size");
    v.raw = json;
    return v;
}

Animation Animation::from_json(const Json& json) {
    Animation a;
    a.file_id = str_field(json, "file_id");
    a.file_unique_id = str_field(json, "file_unique_id");
    a.width = (int)int_field(json, "width");
    a.height = (int)int_field(json, "height");
    a.duration = (int)int_field(json, "duration");
    a.file_name = str_field(json, "file_name");
    a.mime_type = str_field(json, "mime_type");
    a.file_size = int_field(json, "file_size");
    a.raw = json;
    return a;
}

Sticker Sticker::from_json(const Json& json) {
    Sticker s;
    s.file_id = str_field(json, "file_id");
    s.file_unique_id = str_field(json, "file_unique_id");
    s.width = (int)int_field(json, "width");
    s.height = (int)int_field(json, "height");
    s.is_animated = child(json, "is_animated").as_bool(false);
    s.is_video = child(json, "is_video").as_bool(false);
    s.emoji = str_field(json, "emoji");
    s.raw = json;
    return s;
}

Location Location::from_json(const Json& json) {
    Location l;
    l.latitude = child(json, "latitude").as_double(0.0);
    l.longitude = child(json, "longitude").as_double(0.0);
    l.raw = json;
    return l;
}

Contact Contact::from_json(const Json& json) {
    Contact c;
    c.phone_number = str_field(json, "phone_number");
    c.first_name = str_field(json, "first_name");
    c.last_name = str_field(json, "last_name");
    c.user_id = int_field(json, "user_id");
    c.raw = json;
    return c;
}

Poll Poll::from_json(const Json& json) {
    Poll p;
    p.id = str_field(json, "id");
    p.question = str_field(json, "question");
    Json options = child(json, "options");
    options.for_each_array([&](const Json& item) {
        PollOption o;
        o.text = item.get("text").as_string();
        o.voter_count = (int)item.get("voter_count").as_int(0);
        p.options.push_back(std::move(o));
    });
    p.is_closed = child(json, "is_closed").as_bool(false);
    p.is_anonymous = child(json, "is_anonymous").as_bool(true);
    p.type = str_field(json, "type");
    p.allows_multiple_answers = child(json, "allows_multiple_answers").as_bool(false);
    if (child(json, "correct_option_id").valid())
        p.correct_option_id = (int)child(json, "correct_option_id").as_int(-1);
    p.raw = json;
    return p;
}

ChatMember ChatMember::from_json(const Json& json) {
    ChatMember m;
    m.status = str_field(json, "status");
    m.user = opt_of<User>(child(json, "user"), &User::from_json);
    m.until_date = int_field(json, "until_date");
    m.raw = json;
    return m;
}

Message Message::from_json(const Json& json, std::weak_ptr<Bot> bot) {
    Message m;
    m.bot_ = bot;
    m.message_id = int_field(json, "message_id");
    m.from = opt_of<User>(child(json, "from"), &User::from_json);
    m.chat = opt_of<Chat>(child(json, "chat"), &Chat::from_json);
    m.date = int_field(json, "date");
    m.text = str_field(json, "text");
    m.caption = str_field(json, "caption");
    // Caption-only messages carry their entities in caption_entities.
    Json entities = child(json, "caption_entities");
    if (!entities.valid()) entities = child(json, "entities");
    entities.for_each_array([&](const Json& item) {
        m.entities.push_back(MessageEntity::from_json(item));
    });
    Json photos = child(json, "photo");
    if (photos.valid()) {
        Json last = photos.at(photos.size() ? photos.size() - 1 : 0);
        if (last.valid()) m.photo = PhotoSize::from_json(last);
    }
    m.document = opt_of<Document>(child(json, "document"), &Document::from_json);
    m.audio = opt_of<Audio>(child(json, "audio"), &Audio::from_json);
    m.video = opt_of<Video>(child(json, "video"), &Video::from_json);
    m.voice = opt_of<Voice>(child(json, "voice"), &Voice::from_json);
    m.animation = opt_of<Animation>(child(json, "animation"), &Animation::from_json);
    m.sticker = opt_of<Sticker>(child(json, "sticker"), &Sticker::from_json);
    m.location = opt_of<Location>(child(json, "location"), &Location::from_json);
    m.contact = opt_of<Contact>(child(json, "contact"), &Contact::from_json);
    m.poll = opt_of<Poll>(child(json, "poll"), &Poll::from_json);
    Json reply = child(json, "reply_to_message");
    if (reply.valid()) m.reply_to_message = std::make_shared<Message>(Message::from_json(reply, bot));
    m.raw = json;
    return m;
}

std::string Message::command_name() const {
    const std::string& source = text.empty() ? caption : text;
    if (source.empty() || source[0] != '/') return "";
    std::string name;
    for (std::size_t i = 1; i < source.size(); ++i) {
        char c = source[i];
        if (c == ' ' || c == '@' || c == '\n' || c == '\t') break;
        name += c;
    }
    return name;
}

std::vector<std::string> Message::command_args() const {
    std::vector<std::string> out;
    const std::string& source = text.empty() ? caption : text;
    std::size_t pos = source.find(' ');
    if (pos == std::string::npos) return out;
    std::string rest = source.substr(pos + 1);
    std::string token;
    for (char c : rest) {
        if (c == ' ' || c == '\n' || c == '\t') {
            if (!token.empty()) { out.push_back(token); token.clear(); }
        } else token += c;
    }
    if (!token.empty()) out.push_back(token);
    return out;
}

CallbackQuery CallbackQuery::from_json(const Json& json, std::weak_ptr<Bot> bot) {
    CallbackQuery q;
    q.bot_ = bot;
    q.id = str_field(json, "id");
    q.from = opt_of<User>(child(json, "from"), &User::from_json);
    Json msg = child(json, "message");
    if (msg.valid()) q.message = Message::from_json(msg, bot);
    q.chat_instance = str_field(json, "chat_instance");
    q.data = str_field(json, "data");
    q.game_short_name = str_field(json, "game_short_name");
    q.raw = json;
    return q;
}

InlineQuery InlineQuery::from_json(const Json& json) {
    InlineQuery q;
    q.id = str_field(json, "id");
    q.from = opt_of<User>(child(json, "from"), &User::from_json);
    q.query = str_field(json, "query");
    q.offset = str_field(json, "offset");
    q.chat_type = str_field(json, "chat_type");
    q.raw = json;
    return q;
}

ChosenInlineResult ChosenInlineResult::from_json(const Json& json) {
    ChosenInlineResult r;
    r.result_id = str_field(json, "result_id");
    r.from = opt_of<User>(child(json, "from"), &User::from_json);
    r.query = str_field(json, "query");
    r.raw = json;
    return r;
}

ShippingQuery ShippingQuery::from_json(const Json& json) {
    ShippingQuery q;
    q.id = str_field(json, "id");
    q.from = opt_of<User>(child(json, "from"), &User::from_json);
    q.raw = json;
    return q;
}

PreCheckoutQuery PreCheckoutQuery::from_json(const Json& json) {
    PreCheckoutQuery q;
    q.id = str_field(json, "id");
    q.from = opt_of<User>(child(json, "from"), &User::from_json);
    q.invoice_payload = str_field(json, "invoice_payload");
    q.raw = json;
    return q;
}

PollAnswer PollAnswer::from_json(const Json& json) {
    PollAnswer a;
    a.poll_id = str_field(json, "poll_id");
    a.user = opt_of<User>(child(json, "user"), &User::from_json);
    child(json, "option_ids").for_each_array([&](const Json& item) {
        a.option_ids.push_back((int)item.as_int(0));
    });
    a.raw = json;
    return a;
}

ChatMemberUpdated ChatMemberUpdated::from_json(const Json& json) {
    ChatMemberUpdated u;
    u.chat = opt_of<Chat>(child(json, "chat"), &Chat::from_json);
    u.from = opt_of<User>(child(json, "from"), &User::from_json);
    u.date = int_field(json, "date");
    u.old_status = child(json, "old_chat_member").get("status").as_string();
    u.new_status = child(json, "new_chat_member").get("status").as_string();
    u.raw = json;
    return u;
}

Update Update::from_json(const Json& json, std::weak_ptr<Bot> bot) {
    Update u;
    u.update_id = int_field(json, "update_id");
    auto msg = [&](const char* key) {
        Json v = child(json, key);
        if (!v.valid()) return std::optional<Message>();
        return std::optional<Message>(Message::from_json(v, bot));
    };
    u.message = msg("message");
    u.edited_message = msg("edited_message");
    u.channel_post = msg("channel_post");
    u.edited_channel_post = msg("edited_channel_post");
    Json cb = child(json, "callback_query");
    if (cb.valid()) u.callback_query = CallbackQuery::from_json(cb, bot);
    Json iq = child(json, "inline_query");
    if (iq.valid()) u.inline_query = InlineQuery::from_json(iq);
    Json cir = child(json, "chosen_inline_result");
    if (cir.valid()) u.chosen_inline_result = ChosenInlineResult::from_json(cir);
    Json sq = child(json, "shipping_query");
    if (sq.valid()) u.shipping_query = ShippingQuery::from_json(sq);
    Json pcq = child(json, "pre_checkout_query");
    if (pcq.valid()) u.pre_checkout_query = PreCheckoutQuery::from_json(pcq);
    Json poll = child(json, "poll");
    if (poll.valid()) u.poll = Poll::from_json(poll);
    Json pa = child(json, "poll_answer");
    if (pa.valid()) u.poll_answer = PollAnswer::from_json(pa);
    Json cm = child(json, "chat_member");
    if (cm.valid()) u.chat_member = ChatMemberUpdated::from_json(cm);
    Json mcm = child(json, "my_chat_member");
    if (mcm.valid()) u.my_chat_member = ChatMemberUpdated::from_json(mcm);
    u.raw = json;
    return u;
}

int64_t Update::chat_id() const {
    if (message && message->chat) return message->chat->id;
    if (edited_message && edited_message->chat) return edited_message->chat->id;
    if (channel_post && channel_post->chat) return channel_post->chat->id;
    if (edited_channel_post && edited_channel_post->chat) return edited_channel_post->chat->id;
    if (callback_query && callback_query->message && callback_query->message->chat)
        return callback_query->message->chat->id;
    if (chat_member && chat_member->chat) return chat_member->chat->id;
    if (my_chat_member && my_chat_member->chat) return my_chat_member->chat->id;
    return 0;
}

int64_t Update::from_id() const {
    if (message && message->from) return message->from->id;
    if (edited_message && edited_message->from) return edited_message->from->id;
    if (callback_query && callback_query->from) return callback_query->from->id;
    if (inline_query && inline_query->from) return inline_query->from->id;
    if (chosen_inline_result && chosen_inline_result->from) return chosen_inline_result->from->id;
    if (shipping_query && shipping_query->from) return shipping_query->from->id;
    if (pre_checkout_query && pre_checkout_query->from) return pre_checkout_query->from->id;
    if (poll_answer && poll_answer->user) return poll_answer->user->id;
    if (chat_member && chat_member->from) return chat_member->from->id;
    if (my_chat_member && my_chat_member->from) return my_chat_member->from->id;
    return 0;
}

std::string Update::kind() const {
    if (message) return "message";
    if (edited_message) return "edited_message";
    if (channel_post) return "channel_post";
    if (edited_channel_post) return "edited_channel_post";
    if (callback_query) return "callback_query";
    if (inline_query) return "inline_query";
    if (chosen_inline_result) return "chosen_inline_result";
    if (shipping_query) return "shipping_query";
    if (pre_checkout_query) return "pre_checkout_query";
    if (poll) return "poll";
    if (poll_answer) return "poll_answer";
    if (chat_member) return "chat_member";
    if (my_chat_member) return "my_chat_member";
    return "unknown";
}

// ---------------------------------------------------------------------------
//  Keyboards
// ---------------------------------------------------------------------------

Json InlineKeyboardButton::to_json() const {
    JsonBuilder b;
    b.set("text", text);
    if (!callback_data.empty()) b.set("callback_data", callback_data);
    if (!url.empty()) b.set("url", url);
    if (!web_app_url.empty()) b.set("web_app", JsonBuilder().set("url", web_app_url).build());
    if (pay) b.set("pay", true);
    return b.build();
}

Json InlineKeyboardMarkup::to_json() const {
    JsonBuilder rows = JsonBuilder::array();
    for (const auto& r : this->rows) {
        JsonBuilder row_json = JsonBuilder::array();
        for (const auto& button : r) row_json.push(button.to_json());
        rows.push(row_json.build());
    }
    return JsonBuilder().set("inline_keyboard", rows.build()).build();
}

Json KeyboardButton::to_json() const {
    JsonBuilder b;
    b.set("text", text);
    if (request_contact) b.set("request_contact", true);
    if (request_location) b.set("request_location", true);
    return b.build();
}

Json ReplyKeyboardMarkup::to_json() const {
    JsonBuilder rows = JsonBuilder::array();
    for (const auto& r : this->rows) {
        JsonBuilder row_json = JsonBuilder::array();
        for (const auto& button : r) row_json.push(button.to_json());
        rows.push(row_json.build());
    }
    JsonBuilder b;
    b.set("keyboard", rows.build());
    if (resize_keyboard) b.set("resize_keyboard", true);
    if (one_time_keyboard) b.set("one_time_keyboard", true);
    if (!input_field_placeholder.empty()) b.set("input_field_placeholder", input_field_placeholder);
    return b.build();
}

Json ReplyKeyboardRemove::to_json() const {
    JsonBuilder b;
    b.set("remove_keyboard", true);
    if (selective) b.set("selective", true);
    return b.build();
}

Json ForceReply::to_json() const {
    JsonBuilder b;
    b.set("force_reply", true);
    if (selective) b.set("selective", true);
    if (!input_field_placeholder.empty()) b.set("input_field_placeholder", input_field_placeholder);
    return b.build();
}

} // namespace specgram
